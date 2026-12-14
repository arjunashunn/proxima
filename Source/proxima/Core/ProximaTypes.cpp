#include "Core/ProximaTypes.h"

bool FProximaRaidId::TryToGuid(FGuid& OutGuid) const
{
	OutGuid.Invalidate();
	FGuid Parsed;
	if (!FGuid::ParseExact(Value, EGuidFormats::Digits, Parsed) || !Parsed.IsValid() ||
		!Value.Equals(Parsed.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive))
	{
		return false;
	}

	OutGuid = Parsed;
	return true;
}

bool FProximaRaidId::TryFromGuid(const FGuid& Guid, FProximaRaidId& OutRaidId)
{
	OutRaidId.Value.Reset();
	if (!Guid.IsValid())
	{
		return false;
	}

	OutRaidId.Value = Guid.ToString(EGuidFormats::DigitsLower);
	return true;
}
