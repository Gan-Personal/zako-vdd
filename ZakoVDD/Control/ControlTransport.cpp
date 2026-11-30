#include "ControlTransport.h"

#include "CommandDispatcher.h"
#include "..\Device\IndirectDeviceContextWrapper.h"
#include "..\Logging\Logger.h"
#include "..\Util\StringConversion.h"

#include <deque>
#include <mutex>
#include <sstream>
#include <string>
#include <vdd_control_ioctl.h>

using namespace std;

extern WDFDEVICE g_GlobalDevice;

struct TargetProcessOpenContext
{
	DWORD pid = 0;
	HANDLE handle = nullptr;
	DWORD error = 0;
};

struct QueuedVddCommand
{
	std::wstring buffer;
};

static WDFWORKITEM g_CommandWorkItem = nullptr;
static std::mutex g_CommandQueueMutex;
static std::deque<QueuedVddCommand> g_CommandQueue;
static bool g_CommandWorkScheduled = false;

static bool CommandRequiresReadyAdapter(const std::wstring &buffer)
{
	static constexpr const wchar_t *commands[] = {
		L"CREATEMONITOR",
		L"DESTROYMONITOR",
		L"REFRESHMODES",
		L"SETMODES"
	};

	for (const auto *command : commands)
	{
		const size_t length = wcslen(command);
		if (buffer.size() >= length && wcsncmp(buffer.c_str(), command, length) == 0)
		{
			return true;
		}
	}
	return false;
}

static bool AdapterReadyForQueuedCommand(const std::wstring &buffer)
{
	if (!CommandRequiresReadyAdapter(buffer))
	{
		return true;
	}

	WDFDEVICE device = g_GlobalDevice;
	if (device == nullptr)
	{
		return false;
	}

	auto *wrapper = WdfObjectGet_IndirectDeviceContextWrapper(device);
	return wrapper && wrapper->pContext && wrapper->pContext->IsAdapterReady();
}

void ScheduleQueuedCommandWorkItem()
{
	bool enqueueWorker = false;
	{
		lock_guard<mutex> queueLock(g_CommandQueueMutex);
		if (g_CommandWorkItem == nullptr || g_CommandWorkScheduled || g_CommandQueue.empty())
		{
			return;
		}

		if (!AdapterReadyForQueuedCommand(g_CommandQueue.front().buffer))
		{
			return;
		}

		g_CommandWorkScheduled = true;
		enqueueWorker = true;
	}

	if (enqueueWorker)
	{
		WdfWorkItemEnqueue(g_CommandWorkItem);
	}
}

static VOID VddCommandWorkItemCallback(_In_ WDFWORKITEM WorkItem)
{
	UNREFERENCED_PARAMETER(WorkItem);

	// WdfWorkItemEnqueue is intentionally called only after the IOCTL request
	// has been completed. A small deferral guarantees that the originating
	// EvtIddCxDeviceIoControl frame has unwound before any monitor DDI is used.
	Sleep(10);

	for (;;)
	{
		QueuedVddCommand command;
		{
			lock_guard<mutex> queueLock(g_CommandQueueMutex);
			if (g_CommandQueue.empty())
			{
				g_CommandWorkScheduled = false;
				return;
			}
			if (!AdapterReadyForQueuedCommand(g_CommandQueue.front().buffer))
			{
				g_CommandWorkScheduled = false;
				VDD_LOG_INFO("Pausing queued VDD commands until adapter initialization finishes.");
				return;
			}

			command = std::move(g_CommandQueue.front());
			g_CommandQueue.pop_front();
		}

		try
		{
			wchar_t mutableBuffer[2048] = { 0 };
			const size_t copyChars = (command.buffer.size() < 2047) ? command.buffer.size() : 2047;
			if (copyChars > 0)
			{
				RtlCopyMemory(mutableBuffer, command.buffer.data(), copyChars * sizeof(wchar_t));
			}
			mutableBuffer[copyChars] = L'\0';

			VDD_LOG_VERBOSE(("[IOCTL worker] " + WStringToString(command.buffer)).c_str());
			DispatchVddCommandBuffer(mutableBuffer);
		}
		catch (const std::exception &e)
		{
			VDD_LOG_ERROR_STREAM("Exception during asynchronous IOCTL command dispatch: " << e.what());
		}
		catch (...)
		{
			VDD_LOG_ERROR("Unknown exception during asynchronous IOCTL command dispatch");
		}
	}
}

NTSTATUS InitializeCommandWorkItem(_In_ WDFDEVICE Device)
{
	WDF_WORKITEM_CONFIG commandWorkItemConfig;
	WDF_WORKITEM_CONFIG_INIT(&commandWorkItemConfig, VddCommandWorkItemCallback);
	commandWorkItemConfig.AutomaticSerialization = FALSE;

	WDF_OBJECT_ATTRIBUTES commandWorkItemAttributes;
	WDF_OBJECT_ATTRIBUTES_INIT(&commandWorkItemAttributes);
	commandWorkItemAttributes.ParentObject = Device;
	// Work-item callbacks already run at PASSIVE_LEVEL. UMDF rejects an
	// explicit ExecutionLevel on a WDFWORKITEM with
	// STATUS_WDF_EXECUTION_LEVEL_INVALID (0xC0200211) on Windows 10.

	{
		lock_guard<mutex> queueLock(g_CommandQueueMutex);
		g_CommandQueue.clear();
		g_CommandWorkScheduled = false;
	}

	g_CommandWorkItem = nullptr;
	return WdfWorkItemCreate(&commandWorkItemConfig, &commandWorkItemAttributes, &g_CommandWorkItem);
}

static void OpenTargetProcessAsRequestor(WDFREQUEST Request, PVOID Context)
{
	UNREFERENCED_PARAMETER(Request);

	auto* openContext = static_cast<TargetProcessOpenContext*>(Context);
	if (!openContext || openContext->pid == 0)
	{
		return;
	}

	openContext->handle = OpenProcess(PROCESS_DUP_HANDLE, FALSE, openContext->pid);
	if (!openContext->handle)
	{
		openContext->error = GetLastError();
	}
}

static NTSTATUS HandleQueryFrameChannelCaps(WDFREQUEST Request)
{
	PVOID pOutBuffer = nullptr;
	size_t outBufferLen = 0;
	NTSTATUS status = WdfRequestRetrieveOutputBuffer(
	    Request, sizeof(VDD_FRAME_CHANNEL_CAPS), &pOutBuffer, &outBufferLen);
	if (!NT_SUCCESS(status))
	{
		return status;
	}
	if (outBufferLen < sizeof(VDD_FRAME_CHANNEL_CAPS))
	{
		return STATUS_BUFFER_TOO_SMALL;
	}

	auto caps = Microsoft::IndirectDisp::SharedFrameExporter::FrameChannelCaps();
	RtlCopyMemory(pOutBuffer, &caps, sizeof(caps));
	WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(caps));
	return STATUS_SUCCESS;
}

static NTSTATUS HandleOpenFrameChannel(WDFDEVICE Device,
                                       WDFREQUEST Request,
                                       size_t InputBufferLength)
{
	if (InputBufferLength < sizeof(VDD_FRAME_CHANNEL_OPEN_REQUEST))
	{
		return STATUS_INVALID_BUFFER_SIZE;
	}

	PVOID pInBuffer = nullptr;
	size_t inBufferLen = 0;
	NTSTATUS status = WdfRequestRetrieveInputBuffer(
	    Request, sizeof(VDD_FRAME_CHANNEL_OPEN_REQUEST), &pInBuffer, &inBufferLen);
	if (!NT_SUCCESS(status))
	{
		return status;
	}

	PVOID pOutBuffer = nullptr;
	size_t outBufferLen = 0;
	status = WdfRequestRetrieveOutputBuffer(
	    Request, sizeof(VDD_FRAME_CHANNEL_OPEN_RESPONSE), &pOutBuffer, &outBufferLen);
	if (!NT_SUCCESS(status))
	{
		return status;
	}
	if (outBufferLen < sizeof(VDD_FRAME_CHANNEL_OPEN_RESPONSE))
	{
		return STATUS_BUFFER_TOO_SMALL;
	}

	auto request = *static_cast<VDD_FRAME_CHANNEL_OPEN_REQUEST*>(pInBuffer);
	if (request.Size < sizeof(VDD_FRAME_CHANNEL_OPEN_REQUEST) ||
	    request.Version != VDD_FRAME_CHANNEL_OPEN_VERSION)
	{
		return STATUS_INVALID_PARAMETER;
	}

	if (request.TargetProcessId == 0)
	{
		return STATUS_INVALID_PARAMETER;
	}
	const ULONG requestorProcessId = WdfRequestGetRequestorProcessId(Request);
	if (requestorProcessId == 0 || request.TargetProcessId != requestorProcessId)
	{
		VDD_LOG_WARNING_STREAM("[IOCTL] Rejected frame channel target pid="
		                       << request.TargetProcessId << " for requestor pid=" << requestorProcessId);
		return STATUS_ACCESS_DENIED;
	}

	auto* pContext = WdfObjectGet_IndirectDeviceContextWrapper(Device);
	if (!pContext || !pContext->pContext)
	{
		return STATUS_DEVICE_NOT_READY;
	}

	TargetProcessOpenContext openContext = {};
	openContext.pid = request.TargetProcessId;
	// Open the target process while impersonating the IOCTL caller. A caller can
	// only receive duplicated frame-channel handles for a process it can open.
	status = WdfRequestImpersonate(Request, SecurityImpersonation, OpenTargetProcessAsRequestor, &openContext);
	if (!NT_SUCCESS(status))
	{
		VDD_LOG_WARNING_STREAM("[IOCTL] WdfRequestImpersonate failed for frame channel open: 0x"
		                       << std::hex << status);
		return status;
	}
	if (!openContext.handle)
	{
		VDD_LOG_WARNING_STREAM("[IOCTL] OpenProcess(PROCESS_DUP_HANDLE) failed for frame channel pid="
		                       << request.TargetProcessId << " gle=" << openContext.error);
		return STATUS_ACCESS_DENIED;
	}

	VDD_FRAME_CHANNEL_OPEN_RESPONSE response = {};
	status = pContext->pContext->OpenFrameChannel(request, openContext.handle, response);
	CloseHandle(openContext.handle);
	if (!NT_SUCCESS(status))
	{
		return status;
	}

	RtlCopyMemory(pOutBuffer, &response, sizeof(response));
	WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(response));
	return STATUS_SUCCESS;
}

// IddCx redirects every IRP_MJ_DEVICE_CONTROL into its own internal queue
// before any default WDF queue ever sees it. The only way to receive a
// custom IOCTL in an IddCx driver is through this callback registered via
// IDD_CX_CLIENT_CONFIG.EvtIddCxDeviceIoControl. IddCx invokes this hook
// for IOCTLs it does not own; we recognise IOCTL_VDD_PING and
// IOCTL_VDD_COMMAND, and fall through with STATUS_NOT_SUPPORTED for
// everything else so unknown control codes don't hang the request queue.
_Use_decl_annotations_
VOID VirtualDisplayDriverIoDeviceControl(
	WDFDEVICE Device,
	WDFREQUEST Request,
	size_t OutputBufferLength,
	size_t InputBufferLength,
	ULONG IoControlCode)
{
	UNREFERENCED_PARAMETER(OutputBufferLength);

	switch (IoControlCode)
	{
	case IOCTL_VDD_PING:
	{
		// Cheap "is the driver alive" probe used by Sunshine to decide
		// whether to short-circuit to disable_enable instead of waiting on
		// a slow command IOCTL.
		WdfRequestComplete(Request, STATUS_SUCCESS);
		return;
	}

	case IOCTL_VDD_QUERY_FRAME_CHANNEL_CAPS:
	{
		NTSTATUS status = HandleQueryFrameChannelCaps(Request);
		if (!NT_SUCCESS(status))
		{
			WdfRequestComplete(Request, status);
		}
		return;
	}

	case IOCTL_VDD_OPEN_FRAME_CHANNEL:
	{
		NTSTATUS status = HandleOpenFrameChannel(Device, Request, InputBufferLength);
		if (!NT_SUCCESS(status))
		{
			WdfRequestComplete(Request, status);
		}
		return;
	}

	case IOCTL_VDD_COMMAND:
	{
		if (InputBufferLength == 0 || (InputBufferLength % sizeof(wchar_t)) != 0)
		{
			WdfRequestComplete(Request, STATUS_INVALID_BUFFER_SIZE);
			return;
		}

		// Commands are deliberately capped at 2048 wchar_t. Anything larger
		// is almost certainly malformed input.
		if (InputBufferLength > 2048 * sizeof(wchar_t))
		{
			WdfRequestComplete(Request, STATUS_BUFFER_OVERFLOW);
			return;
		}

		PVOID pInBuffer = nullptr;
		size_t inBufferLen = 0;
		NTSTATUS status = WdfRequestRetrieveInputBuffer(Request, sizeof(wchar_t), &pInBuffer, &inBufferLen);
		if (!NT_SUCCESS(status))
		{
			WdfRequestComplete(Request, status);
			return;
		}

		// Copy into a persistent FIFO queue, complete the IddCx-owned IOCTL
		// request FIRST, and only then schedule the passive worker. On Win10
		// (IddCx 1.5.1), keeping this IOCTL pending while calling
		// IddCxMonitorCreate returns STATUS_OPERATION_IN_PROGRESS (0xC0000476)
		// even from another thread.
		size_t copyLen = inBufferLen;
		if (copyLen > (2048 - 1) * sizeof(wchar_t))
		{
			copyLen = (2048 - 1) * sizeof(wchar_t);
		}
		const auto *input = static_cast<const wchar_t *>(pInBuffer);
		std::wstring command(input, copyLen / sizeof(wchar_t));
		while (!command.empty() && command.back() == L'\0')
		{
			command.pop_back();
		}

		{
			lock_guard<mutex> queueLock(g_CommandQueueMutex);
			g_CommandQueue.push_back({std::move(command)});
		}

		WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, 0);
		ScheduleQueuedCommandWorkItem();
		return;
	}

	default:
		WdfRequestComplete(Request, STATUS_NOT_SUPPORTED);
		return;
	}
}

// 优先从环境变量读取配置路径，如果没有则回退到注册表读取
