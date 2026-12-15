#pragma once

#include "CoreMinimal.h"

namespace ProximaAccessibility
{
	// A contiguous page that always contains the current selection when capacity is positive.
	PROXIMA_API void VisibleRange(int32 Count, int32 Selected, int32 Capacity, int32& OutStart, int32& OutEnd);
	// Preserve the original size when the viewport cannot accommodate enlarged text.
	PROXIMA_API float HudTextScale(float Preferred, float AvailableHeight, float BaseLineHeight, int32 LineCount);
	PROXIMA_API float FitContentScale(float Preferred, float AvailableWidth, float AvailableHeight,
		float ContentWidth, float ContentHeight);
	PROXIMA_API int32 CaptionCapacity(float CanvasHeight, float MinimumY, float LineHeight, int32 Count);
}
