#pragma once

#include "..\Driver.h"

EVT_IDD_CX_DEVICE_IO_CONTROL VirtualDisplayDriverIoDeviceControl;

NTSTATUS InitializeCommandWorkItem(_In_ WDFDEVICE Device);
void ScheduleQueuedCommandWorkItem();
