#include "Accessibility/ProximaAccessibleLayout.h"

void ProximaAccessibility::VisibleRange(int32 Count, int32 Selected, int32 Capacity, int32& OutStart, int32& OutEnd)
{
	OutStart = OutEnd = 0;
	if (Count <= 0 || Capacity <= 0) { return; }
	const int32 Visible = FMath::Min(Count, Capacity);
	const int32 SafeSelection = FMath::Clamp(Selected, 0, Count - 1);
	OutStart = FMath::Clamp(SafeSelection - Visible / 2, 0, Count - Visible);
	OutEnd = OutStart + Visible;
}

float ProximaAccessibility::HudTextScale(float Preferred, float AvailableHeight, float BaseLineHeight, int32 LineCount)
{
	if (!FMath::IsFinite(Preferred) || !FMath::IsFinite(AvailableHeight) || !FMath::IsFinite(BaseLineHeight) ||
		Preferred <= 1.0f || AvailableHeight <= 0.0f || BaseLineHeight <= 0.0f || LineCount <= 0)
	{
		return 1.0f;
	}
	return FMath::Max(1.0f, FMath::Min(Preferred, AvailableHeight / (BaseLineHeight * LineCount)));
}

float ProximaAccessibility::FitContentScale(float Preferred, float AvailableWidth, float AvailableHeight,
	float ContentWidth, float ContentHeight)
{
	if (!FMath::IsFinite(Preferred) || !FMath::IsFinite(AvailableWidth) || !FMath::IsFinite(AvailableHeight) ||
		!FMath::IsFinite(ContentWidth) || !FMath::IsFinite(ContentHeight) ||
		Preferred <= 0.0f || AvailableWidth <= 0.0f || AvailableHeight <= 0.0f ||
		ContentWidth <= 0.0f || ContentHeight <= 0.0f)
	{
		return 0.0f;
	}
	return FMath::Min(Preferred, FMath::Min(AvailableWidth / ContentWidth, AvailableHeight / ContentHeight));
}

int32 ProximaAccessibility::CaptionCapacity(float CanvasHeight, float MinimumY, float LineHeight, int32 Count)
{
	if (!FMath::IsFinite(CanvasHeight) || !FMath::IsFinite(MinimumY) || !FMath::IsFinite(LineHeight) ||
		CanvasHeight <= 0.0f || MinimumY < 0.0f || LineHeight <= 0.0f || Count <= 0)
	{
		return 0;
	}
	const float Available = CanvasHeight - MinimumY - 16.0f;
	return Available < LineHeight ? 0 : FMath::Min(Count, FMath::FloorToInt(Available / LineHeight));
}
