#include "Bosses/ProximaBossEncounter.h"

#include "Combat/ProximaHealthComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "HAL/PlatformTime.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"

namespace
{
    bool ReadText(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FString& OutValue)
    {
        return Object.IsValid() && Object->TryGetStringField(Key, OutValue) &&
            !OutValue.IsEmpty() && OutValue.Len() <= 128 &&
            OutValue == OutValue.TrimStartAndEnd();
    }

    bool ReadNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, double Minimum,
        double Maximum, float& OutValue)
    {
        double Value = 0.0;
        if (!Object.IsValid() || !Object->HasTypedField<EJson::Number>(Key) ||
            !Object->TryGetNumberField(Key, Value) || !FMath::IsFinite(Value) ||
            Value < Minimum || Value > Maximum)
        {
            return false;
        }
        OutValue = static_cast<float>(Value);
        return true;
    }

    bool ReadInteger(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, int32 Minimum,
        int32 Maximum, int32& OutValue)
    {
        double Value = 0.0;
        if (!Object.IsValid() || !Object->HasTypedField<EJson::Number>(Key) ||
            !Object->TryGetNumberField(Key, Value) || !FMath::IsFinite(Value) ||
            Value < Minimum || Value > Maximum || FMath::FloorToDouble(Value) != Value)
        {
            return false;
        }
        OutValue = static_cast<int32>(Value);
        return true;
    }

    bool ReadStringArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key,
        TArray<FName>& OutValues)
    {
        const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
        if (!Object.IsValid() || !Object->TryGetArrayField(Key, Values) ||
            !Values || Values->IsEmpty() || Values->Num() > 16)
        {
            return false;
        }

        TSet<FName> Seen;
        for (const TSharedPtr<FJsonValue>& Value : *Values)
        {
            FString Text;
            if (!Value.IsValid() || Value->Type != EJson::String ||
                !Value->TryGetString(Text) || Text.IsEmpty() || Text.Len() > 128 ||
                Text != Text.TrimStartAndEnd())
            {
                return false;
            }
            const FName Name(*Text);
            if (Seen.Contains(Name))
            {
                return false;
            }
            Seen.Add(Name);
            OutValues.Add(Name);
        }
        return true;
    }

    bool ParseActionKind(const FString& Value, EProximaBossActionKind& OutKind)
    {
        if (Value == TEXT("single_target_attack"))
        {
            OutKind = EProximaBossActionKind::SingleTargetAttack;
        }
        else if (Value == TEXT("area_attack"))
        {
            OutKind = EProximaBossActionKind::AreaAttack;
        }
        else if (Value == TEXT("reposition"))
        {
            OutKind = EProximaBossActionKind::Reposition;
        }
        else if (Value == TEXT("defensive_action"))
        {
            OutKind = EProximaBossActionKind::DefensiveAction;
        }
        else
        {
            return false;
        }
        return true;
    }

    bool ParseTargetPolicy(const FString& Value, EProximaBossTargetPolicy& OutPolicy)
    {
        if (Value == TEXT("required"))
        {
            OutPolicy = EProximaBossTargetPolicy::Required;
        }
        else if (Value == TEXT("optional"))
        {
            OutPolicy = EProximaBossTargetPolicy::Optional;
        }
        else if (Value == TEXT("none"))
        {
            OutPolicy = EProximaBossTargetPolicy::None;
        }
        else
        {
            return false;
        }
        return true;
    }

    bool IsSupportedActionKind(EProximaBossActionKind Kind)
    {
        return Kind == EProximaBossActionKind::SingleTargetAttack ||
            Kind == EProximaBossActionKind::AreaAttack ||
            Kind == EProximaBossActionKind::Reposition ||
            Kind == EProximaBossActionKind::DefensiveAction;
    }

    bool IsSupportedTargetPolicy(EProximaBossTargetPolicy Policy)
    {
        return Policy == EProximaBossTargetPolicy::Required ||
            Policy == EProximaBossTargetPolicy::Optional ||
            Policy == EProximaBossTargetPolicy::None;
    }

    bool ParseAbilityProfile(const TSharedPtr<FJsonObject>& Record,
        FProximaBossAbilityDefinition& OutAbility)
    {
        FString AbilityId, ActionKind, TargetPolicy;
        if (!ReadText(Record, TEXT("ability_id"), AbilityId) ||
            !ReadText(Record, TEXT("action_kind"), ActionKind) ||
            !ReadText(Record, TEXT("target_policy"), TargetPolicy) ||
            !ParseActionKind(ActionKind, OutAbility.ActionKind) ||
            !ParseTargetPolicy(TargetPolicy, OutAbility.TargetPolicy) ||
            !ReadNumber(Record, TEXT("minimum_range_cm"), 0.0, 100000.0, OutAbility.MinimumRangeCm) ||
            !ReadNumber(Record, TEXT("maximum_range_cm"), 0.0, 100000.0, OutAbility.MaximumRangeCm) ||
            !ReadNumber(Record, TEXT("telegraph_seconds"), 0.05, 60.0, OutAbility.TelegraphSeconds) ||
            !ReadNumber(Record, TEXT("recovery_seconds"), 0.05, 60.0, OutAbility.RecoverySeconds) ||
            !ReadNumber(Record, TEXT("cooldown_seconds"), 0.05, 300.0, OutAbility.CooldownSeconds))
        {
            return false;
        }
        OutAbility.AbilityId = FName(*AbilityId);
        return true;
    }

    const TSharedPtr<FJsonObject> AsObject(const TSharedPtr<FJsonValue>& Value)
    {
        return Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
    }

    const FProximaBossTargetCandidate* FindCandidate(const TArray<FProximaBossTargetCandidate>& Candidates,
        const FProximaBossAbilityDefinition& Ability, const TWeakObjectPtr<AActor>& RequiredTarget)
    {
        TArray<const FProximaBossTargetCandidate*> Ordered;
        for (const FProximaBossTargetCandidate& Candidate : Candidates)
        {
            AActor* Actor = Candidate.Actor.Get();
            if (!IsValid(Actor) || !Candidate.bServerVisible ||
                !FMath::IsFinite(Candidate.DistanceCm) || Candidate.DistanceCm < 0.0f ||
                Candidate.DistanceCm < Ability.MinimumRangeCm ||
                Candidate.DistanceCm > Ability.MaximumRangeCm ||
                (RequiredTarget.IsValid() && Actor != RequiredTarget.Get()))
            {
                continue;
            }
            Ordered.Add(&Candidate);
        }
        Ordered.Sort([](const FProximaBossTargetCandidate* Left,
            const FProximaBossTargetCandidate* Right)
        {
            if (!FMath::IsNearlyEqual(Left->DistanceCm, Right->DistanceCm))
            {
                return Left->DistanceCm < Right->DistanceCm;
            }
            const AActor* LeftActor = Left->Actor.Get();
            const AActor* RightActor = Right->Actor.Get();
            return LeftActor && RightActor
                ? LeftActor->GetPathName().Compare(RightActor->GetPathName(), ESearchCase::CaseSensitive) < 0
                : LeftActor != nullptr;
        });
        return Ordered.IsEmpty() ? nullptr : Ordered[0];
    }
}

bool FProximaBossEncounterDefinition::IsValid(FString* OutFailureReason) const
{
    const auto Fail = [OutFailureReason](const TCHAR* Reason)
    {
        if (OutFailureReason)
        {
            *OutFailureReason = Reason;
        }
        return false;
    };

    if (BossId.IsNone() || !BossId.ToString().StartsWith(TEXT("shipboard.boss.")) ||
        RoleDescription.IsEmpty() || RoleDescription.Len() > 128 ||
        RoleDescription != RoleDescription.TrimStartAndEnd() ||
        BossId.ToString().Len() > 128 || Revision < 1 || Revision > 1000000 ||
        MaxCandidates < 1 || MaxCandidates > 64 || Abilities.IsEmpty() ||
        Abilities.Num() > 64 || Phases.Num() < 2 || Phases.Num() > 8)
    {
        return Fail(TEXT("Boss identity, revision, candidate limit, ability list, or phase count is invalid."));
    }

    TMap<FName, const FProximaBossAbilityDefinition*> AbilityById;
    for (const FProximaBossAbilityDefinition& Ability : Abilities)
    {
        const FString Id = Ability.AbilityId.ToString();
        if (Ability.AbilityId.IsNone() || !Id.StartsWith(TEXT("shipboard.boss_profile.")) ||
            Id.Len() > 128 || AbilityById.Contains(Ability.AbilityId) ||
            !FMath::IsFinite(Ability.MinimumRangeCm) || Ability.MinimumRangeCm < 0.0f ||
            !FMath::IsFinite(Ability.MaximumRangeCm) || Ability.MaximumRangeCm < Ability.MinimumRangeCm ||
            Ability.MaximumRangeCm > 100000.0f ||
            !IsSupportedActionKind(Ability.ActionKind) ||
            !IsSupportedTargetPolicy(Ability.TargetPolicy) ||
            !FMath::IsFinite(Ability.TelegraphSeconds) || Ability.TelegraphSeconds < 0.05f ||
            Ability.TelegraphSeconds > 60.0f ||
            !FMath::IsFinite(Ability.RecoverySeconds) || Ability.RecoverySeconds < 0.05f ||
            Ability.RecoverySeconds > 60.0f ||
            !FMath::IsFinite(Ability.CooldownSeconds) || Ability.CooldownSeconds < 0.05f ||
            Ability.CooldownSeconds > 300.0f ||
            (Ability.TargetPolicy == EProximaBossTargetPolicy::None &&
                (Ability.MinimumRangeCm != 0.0f || Ability.MaximumRangeCm != 0.0f)) ||
            (Ability.TargetPolicy == EProximaBossTargetPolicy::Required &&
                Ability.MaximumRangeCm <= 0.0f) ||
            ((Ability.ActionKind == EProximaBossActionKind::SingleTargetAttack ||
                Ability.ActionKind == EProximaBossActionKind::AreaAttack) &&
                Ability.TargetPolicy != EProximaBossTargetPolicy::Required))
        {
            return Fail(TEXT("Boss ability profile is invalid or duplicated."));
        }
        AbilityById.Add(Ability.AbilityId, &Ability);
    }

    TSet<FName> PhaseIds;
    TSet<FName> ReferencedAbilities;
    float PreviousThreshold = 1.01f;
    for (int32 PhaseIndex = 0; PhaseIndex < Phases.Num(); ++PhaseIndex)
    {
        const FProximaBossPhaseDefinition& Phase = Phases[PhaseIndex];
        if (Phase.PhaseId.IsNone() || PhaseIds.Contains(Phase.PhaseId) ||
            !FMath::IsFinite(Phase.HealthThreshold) || Phase.HealthThreshold < 0.0f ||
            Phase.HealthThreshold > 1.0f || Phase.HealthThreshold >= PreviousThreshold ||
            Phase.AbilityIds.IsEmpty() || Phase.AbilityIds.Num() > 16)
        {
            return Fail(TEXT("Boss phase identity, health threshold, or ability list is invalid."));
        }
        if (PhaseIndex == 0 && !FMath::IsNearlyEqual(Phase.HealthThreshold, 1.0f))
        {
            return Fail(TEXT("The opening phase must start at full health."));
        }
        PhaseIds.Add(Phase.PhaseId);
        PreviousThreshold = Phase.HealthThreshold;

        TSet<FName> PhaseAbilities;
        for (const FName AbilityId : Phase.AbilityIds)
        {
            if (!AbilityById.Contains(AbilityId) || PhaseAbilities.Contains(AbilityId))
            {
                return Fail(TEXT("Boss phase references an unknown or duplicate ability profile."));
            }
            PhaseAbilities.Add(AbilityId);
            ReferencedAbilities.Add(AbilityId);
        }
    }
    if (ReferencedAbilities.Num() != AbilityById.Num())
    {
        return Fail(TEXT("Every declared ability profile must be used by a phase."));
    }
    return true;
}

bool FProximaBossEncounterDefinition::ParseCatalog(const TSharedPtr<FJsonObject>& Catalog,
    TArray<FProximaBossEncounterDefinition>& OutDefinitions, FString& OutFailureReason)
{
    OutDefinitions.Reset();
    OutFailureReason.Reset();
    int32 SchemaVersion = 0;
    int32 MaxCandidates = 0;
    FString CatalogId, CatalogVersion, ContentStatus, SettingScope;
    const TArray<TSharedPtr<FJsonValue>>* ProfileValues = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* BossValues = nullptr;
    if (!ReadInteger(Catalog, TEXT("schema_version"), 1, 1, SchemaVersion) ||
        !ReadText(Catalog, TEXT("catalog_id"), CatalogId) ||
        CatalogId != TEXT("proxima.shipboard.boss_roster") ||
        !ReadText(Catalog, TEXT("catalog_version"), CatalogVersion) ||
        !ReadText(Catalog, TEXT("content_status"), ContentStatus) ||
        ContentStatus != TEXT("approved") ||
        !ReadText(Catalog, TEXT("setting_scope"), SettingScope) ||
        SettingScope != TEXT("generation_ship") ||
        !ReadInteger(Catalog, TEXT("max_candidates"), 1, 64, MaxCandidates) ||
        !Catalog->TryGetArrayField(TEXT("ability_profiles"), ProfileValues) ||
        !ProfileValues || ProfileValues->IsEmpty() || ProfileValues->Num() > 128 ||
        !Catalog->TryGetArrayField(TEXT("bosses"), BossValues) ||
        !BossValues || BossValues->Num() < 20 || BossValues->Num() > 1000)
    {
        OutFailureReason = TEXT("Boss catalog envelope is invalid.");
        return false;
    }

    TMap<FName, FProximaBossAbilityDefinition> Profiles;
    for (const TSharedPtr<FJsonValue>& Value : *ProfileValues)
    {
        FProximaBossAbilityDefinition Profile;
        if (!ParseAbilityProfile(AsObject(Value), Profile) || Profiles.Contains(Profile.AbilityId))
        {
            OutFailureReason = TEXT("Boss catalog contains an invalid or duplicate ability profile.");
            return false;
        }
        const FName ProfileId = Profile.AbilityId;
        Profiles.Add(ProfileId, MoveTemp(Profile));
    }

    TArray<FProximaBossEncounterDefinition> Definitions;
    TSet<FName> BossIds;
    TSet<FString> RoleDescriptions;
    TSet<FName> CatalogReferencedProfiles;
    TSet<FString> EncounterSchedules;
    for (const TSharedPtr<FJsonValue>& Value : *BossValues)
    {
        const TSharedPtr<FJsonObject> Record = AsObject(Value);
        FString BossIdText, RoleDescription;
        int32 Revision = 0;
        const TArray<TSharedPtr<FJsonValue>>* PhaseValues = nullptr;
        if (!ReadText(Record, TEXT("boss_id"), BossIdText) ||
            !ReadText(Record, TEXT("role"), RoleDescription) ||
            !ReadInteger(Record, TEXT("revision"), 1, 1000000, Revision) ||
            !Record->TryGetArrayField(TEXT("phases"), PhaseValues) ||
            !PhaseValues || PhaseValues->Num() < 2 || PhaseValues->Num() > 8)
        {
            OutFailureReason = TEXT("Boss entry identity or phase list is invalid.");
            return false;
        }

        FProximaBossEncounterDefinition Definition;
        Definition.BossId = FName(*BossIdText);
        Definition.RoleDescription = MoveTemp(RoleDescription);
        Definition.Revision = Revision;
        Definition.MaxCandidates = MaxCandidates;
        for (const TSharedPtr<FJsonValue>& PhaseValue : *PhaseValues)
        {
            const TSharedPtr<FJsonObject> PhaseObject = AsObject(PhaseValue);
            FString PhaseId;
            float Threshold = 0.0f;
            TArray<FName> AbilityIds;
            if (!ReadText(PhaseObject, TEXT("phase_id"), PhaseId) ||
                !ReadNumber(PhaseObject, TEXT("health_threshold"), 0.0, 1.0, Threshold) ||
                !ReadStringArray(PhaseObject, TEXT("ability_profile_ids"), AbilityIds))
            {
                OutFailureReason = TEXT("Boss phase record is invalid.");
                return false;
            }
            FProximaBossPhaseDefinition Phase;
            Phase.PhaseId = FName(*PhaseId);
            Phase.HealthThreshold = Threshold;
            Phase.AbilityIds = MoveTemp(AbilityIds);
            Definition.Phases.Add(MoveTemp(Phase));
        }

        TSet<FName> UsedProfiles;
        for (const FProximaBossPhaseDefinition& Phase : Definition.Phases)
        {
            for (const FName ProfileId : Phase.AbilityIds)
            {
                const FProximaBossAbilityDefinition* Profile = Profiles.Find(ProfileId);
                if (!Profile)
                {
                    OutFailureReason = TEXT("Boss phase references an unknown ability profile.");
                    return false;
                }
                UsedProfiles.Add(ProfileId);
                CatalogReferencedProfiles.Add(ProfileId);
            }
        }
        for (const FName ProfileId : UsedProfiles)
        {
            Definition.Abilities.Add(Profiles.FindChecked(ProfileId));
        }
        if (BossIds.Contains(Definition.BossId))
        {
            OutFailureReason = TEXT("Boss catalog contains a duplicate boss identity.");
            return false;
        }
        if (RoleDescriptions.Contains(Definition.RoleDescription))
        {
            OutFailureReason = TEXT("Boss catalog contains a duplicate authored role.");
            return false;
        }
        if (!Definition.IsValid(&OutFailureReason))
        {
            return false;
        }
        FString ScheduleSignature;
        for (const FProximaBossPhaseDefinition& Phase : Definition.Phases)
        {
            ScheduleSignature += Phase.PhaseId.ToString();
            ScheduleSignature += TEXT(":");
            ScheduleSignature += FString::SanitizeFloat(Phase.HealthThreshold);
            for (const FName AbilityId : Phase.AbilityIds)
            {
                ScheduleSignature += TEXT("|");
                ScheduleSignature += AbilityId.ToString();
            }
            ScheduleSignature += TEXT(";");
        }
        if (EncounterSchedules.Contains(ScheduleSignature))
        {
            OutFailureReason = TEXT("Boss catalog contains duplicate phase schedules.");
            return false;
        }
        EncounterSchedules.Add(MoveTemp(ScheduleSignature));
        BossIds.Add(Definition.BossId);
        RoleDescriptions.Add(Definition.RoleDescription);
        Definitions.Add(MoveTemp(Definition));
    }
    if (CatalogReferencedProfiles.Num() != Profiles.Num())
    {
        OutFailureReason = TEXT("Boss catalog contains an unused ability profile.");
        return false;
    }

    OutDefinitions = MoveTemp(Definitions);
    OutFailureReason.Reset();
    return true;
}

bool FProximaBossEncounterMachine::ConfigureOnServer(
    const FProximaBossEncounterDefinition& InDefinition, const FGuid& InRaidId,
    const FGuid& InBossEntityId, bool bHasAuthority)
{
    FString Failure;
    if (!bHasAuthority || State != EProximaBossEncounterState::Disabled ||
        !InRaidId.IsValid() || !InBossEntityId.IsValid() ||
        !InDefinition.IsValid(&Failure))
    {
        return false;
    }
    Definition = InDefinition;
    RaidId = InRaidId;
    BossEntityId = InBossEntityId;
    State = EProximaBossEncounterState::Idle;
    CurrentPhaseIndex = INDEX_NONE;
    return true;
}

int32 FProximaBossEncounterMachine::SelectPhase(float HealthFraction) const
{
    int32 Selected = 0;
    for (int32 Index = 1; Index < Definition.Phases.Num(); ++Index)
    {
        if (HealthFraction <= Definition.Phases[Index].HealthThreshold)
        {
            Selected = Index;
        }
    }
    return Selected;
}

const FProximaBossAbilityDefinition* FProximaBossEncounterMachine::FindAbility(FName AbilityId) const
{
    return Definition.Abilities.FindByPredicate([AbilityId](const FProximaBossAbilityDefinition& Ability)
    {
        return Ability.AbilityId == AbilityId;
    });
}

void FProximaBossEncounterMachine::SetEvent(FProximaBossEncounterOutput& Output,
    EProximaBossEncounterEventKind Kind, FName AbilityId, FGuid RequestId)
{
    Output.Event.Kind = Kind;
    Output.Event.State = State;
    Output.Event.RaidId = RaidId;
    Output.Event.BossEntityId = BossEntityId;
    Output.Event.BossId = Definition.BossId;
    Output.Event.PhaseId = CurrentPhaseIndex >= 0 && Definition.Phases.IsValidIndex(CurrentPhaseIndex)
        ? Definition.Phases[CurrentPhaseIndex].PhaseId : NAME_None;
    Output.Event.AbilityId = AbilityId;
    Output.Event.RequestId = RequestId;
    Output.Event.ActionSequence = RequestId.IsValid() ? PendingActionSequence : 0;
    Output.Event.EventSequence = ++EventSequence;
    Output.State = State;
}

bool FProximaBossEncounterMachine::AdvanceOnServer(const FProximaBossEncounterFrame& Frame,
    bool bHasAuthority, FProximaBossEncounterOutput& OutOutput)
{
    OutOutput = FProximaBossEncounterOutput();
    if (!bHasAuthority || State == EProximaBossEncounterState::Disabled ||
        State == EProximaBossEncounterState::Defeated ||
        !FMath::IsFinite(Frame.ServerTimeSeconds) ||
        Frame.ServerTimeSeconds < 0.0 || Frame.FrameSequence <= LastFrameSequence ||
        Frame.ServerTimeSeconds < LastFrameTimeSeconds ||
        !FMath::IsFinite(Frame.HealthFraction) || Frame.HealthFraction < 0.0f ||
        Frame.HealthFraction > 1.0f || Frame.Targets.Num() > Definition.MaxCandidates)
    {
        return false;
    }
    TSet<const AActor*> SeenTargets;
    for (const FProximaBossTargetCandidate& Candidate : Frame.Targets)
    {
        const AActor* Actor = Candidate.Actor.Get();
        if (!IsValid(Actor) || SeenTargets.Contains(Actor) ||
            !FMath::IsFinite(Candidate.DistanceCm) || Candidate.DistanceCm < 0.0f)
        {
            return false;
        }
        SeenTargets.Add(Actor);
    }
    LastFrameSequence = Frame.FrameSequence;
    LastFrameTimeSeconds = Frame.ServerTimeSeconds;

    if (Frame.HealthFraction <= 0.0f)
    {
        const FGuid CancelledRequestId = PendingRequestId;
        State = EProximaBossEncounterState::Defeated;
        PendingRequestId.Invalidate();
        PendingAbilityId = NAME_None;
        PendingTarget.Reset();
        OutOutput.bDefeated = true;
        SetEvent(OutOutput, EProximaBossEncounterEventKind::Defeated,
            NAME_None, CancelledRequestId);
        return true;
    }

    const int32 SelectedPhase = CurrentPhaseIndex == INDEX_NONE
        ? SelectPhase(Frame.HealthFraction)
        : FMath::Max(CurrentPhaseIndex, SelectPhase(Frame.HealthFraction));
    if (State != EProximaBossEncounterState::AwaitingResolution &&
        SelectedPhase != CurrentPhaseIndex)
    {
        const bool bHadTelegraph = State == EProximaBossEncounterState::Telegraph;
        const FGuid CancelledRequestId = PendingRequestId;
        State = EProximaBossEncounterState::Idle;
        CurrentPhaseIndex = SelectedPhase;
        NextAbilityIndex = 0;
        PendingRequestId.Invalidate();
        PendingAbilityId = NAME_None;
        PendingTarget.Reset();
        OutOutput.bPhaseChanged = true;
        OutOutput.bTelegraphCancelled = bHadTelegraph;
        SetEvent(OutOutput, bHadTelegraph
            ? EProximaBossEncounterEventKind::TelegraphCancelled
            : EProximaBossEncounterEventKind::PhaseChanged,
            NAME_None, CancelledRequestId);
        return true;
    }

    if (State == EProximaBossEncounterState::AwaitingResolution)
    {
        return true;
    }
    if (State == EProximaBossEncounterState::Recovery)
    {
        if (Frame.ServerTimeSeconds < StateDeadlineSeconds)
        {
            return true;
        }
        State = EProximaBossEncounterState::Idle;
    }

    if (State == EProximaBossEncounterState::Telegraph)
    {
        const FProximaBossAbilityDefinition* Ability = FindAbility(PendingAbilityId);
        if (!Ability)
        {
            State = EProximaBossEncounterState::Disabled;
            SetEvent(OutOutput, EProximaBossEncounterEventKind::Disabled);
            return true;
        }
        const FProximaBossTargetCandidate* Target = nullptr;
        if (Ability->TargetPolicy != EProximaBossTargetPolicy::None)
        {
            Target = FindCandidate(Frame.Targets, *Ability, PendingTarget);
            if (!Target && Ability->TargetPolicy == EProximaBossTargetPolicy::Required)
            {
                State = EProximaBossEncounterState::Idle;
                const FGuid CancelledRequestId = PendingRequestId;
                PendingRequestId.Invalidate();
                PendingAbilityId = NAME_None;
                PendingTarget.Reset();
                OutOutput.bTelegraphCancelled = true;
                SetEvent(OutOutput, EProximaBossEncounterEventKind::TelegraphCancelled,
                    NAME_None, CancelledRequestId);
                return true;
            }
        }
        if (Frame.ServerTimeSeconds < StateDeadlineSeconds)
        {
            return true;
        }

        State = EProximaBossEncounterState::AwaitingResolution;
        PendingActionSequence = ++ActionSequence;
        OutOutput.bActionRequested = true;
        OutOutput.ActionIntent.RaidId = RaidId;
        OutOutput.ActionIntent.BossEntityId = BossEntityId;
        OutOutput.ActionIntent.RequestId = PendingRequestId;
        OutOutput.ActionIntent.BossId = Definition.BossId;
        OutOutput.ActionIntent.PhaseId = Definition.Phases[CurrentPhaseIndex].PhaseId;
        OutOutput.ActionIntent.AbilityId = Ability->AbilityId;
        OutOutput.ActionIntent.ActionKind = Ability->ActionKind;
        OutOutput.ActionIntent.ActionSequence = PendingActionSequence;
        OutOutput.ActionIntent.Target = Target ? Target->Actor : TWeakObjectPtr<AActor>();
        SetEvent(OutOutput, EProximaBossEncounterEventKind::ActionRequested,
            Ability->AbilityId, PendingRequestId);
        return true;
    }

    if (State != EProximaBossEncounterState::Idle ||
        !Definition.Phases.IsValidIndex(CurrentPhaseIndex))
    {
        return false;
    }

    const FProximaBossPhaseDefinition& Phase = Definition.Phases[CurrentPhaseIndex];
    for (int32 Offset = 0; Offset < Phase.AbilityIds.Num(); ++Offset)
    {
        const int32 Index = (NextAbilityIndex + Offset) % Phase.AbilityIds.Num();
        const FName AbilityId = Phase.AbilityIds[Index];
        const FProximaBossAbilityDefinition* Ability = FindAbility(AbilityId);
        if (!Ability || Frame.ServerTimeSeconds < CooldownUntil.FindRef(AbilityId))
        {
            continue;
        }

        const FProximaBossTargetCandidate* Target = nullptr;
        if (Ability->TargetPolicy != EProximaBossTargetPolicy::None)
        {
            Target = FindCandidate(Frame.Targets, *Ability, TWeakObjectPtr<AActor>());
            if (!Target && Ability->TargetPolicy == EProximaBossTargetPolicy::Required)
            {
                continue;
            }
        }

        PendingRequestId = FGuid::NewGuid();
        PendingActionSequence = 0;
        PendingAbilityId = AbilityId;
        PendingTarget = Target ? Target->Actor : TWeakObjectPtr<AActor>();
        NextAbilityIndex = (Index + 1) % Phase.AbilityIds.Num();
        State = EProximaBossEncounterState::Telegraph;
        StateDeadlineSeconds = Frame.ServerTimeSeconds + Ability->TelegraphSeconds;
        OutOutput.bTelegraphStarted = true;
        SetEvent(OutOutput, EProximaBossEncounterEventKind::TelegraphStarted,
            AbilityId, PendingRequestId);
        return true;
    }
    OutOutput.State = State;
    return true;
}

bool FProximaBossEncounterMachine::ResolveActionOnServer(const FGuid& RequestId,
    uint64 InActionSequence, bool bAccepted, double ServerTimeSeconds, bool bHasAuthority,
    FProximaBossEncounterOutput& OutOutput)
{
    OutOutput = FProximaBossEncounterOutput();
    if (!bHasAuthority || State != EProximaBossEncounterState::AwaitingResolution ||
        !RequestId.IsValid() || RequestId != PendingRequestId ||
        InActionSequence == 0 || InActionSequence != PendingActionSequence ||
        !FMath::IsFinite(ServerTimeSeconds) || ServerTimeSeconds < LastFrameTimeSeconds)
    {
        return false;
    }
    const FProximaBossAbilityDefinition* Ability = FindAbility(PendingAbilityId);
    if (!Ability)
    {
        return false;
    }
    if (bAccepted)
    {
        CooldownUntil.Add(Ability->AbilityId, ServerTimeSeconds + Ability->CooldownSeconds);
    }
    LastFrameTimeSeconds = ServerTimeSeconds;
    State = EProximaBossEncounterState::Recovery;
    StateDeadlineSeconds = ServerTimeSeconds + Ability->RecoverySeconds;
    PendingRequestId.Invalidate();
    PendingAbilityId = NAME_None;
    PendingTarget.Reset();
    OutOutput.bActionResolved = true;
    SetEvent(OutOutput, EProximaBossEncounterEventKind::ActionResolved,
        Ability->AbilityId, RequestId);
    return true;
}

void FProximaBossEncounterMachine::DisableOnServer(bool bHasAuthority,
    FProximaBossEncounterOutput& OutOutput)
{
    OutOutput = FProximaBossEncounterOutput();
    if (!bHasAuthority || State == EProximaBossEncounterState::Disabled)
    {
        return;
    }
    const FGuid CancelledRequestId = PendingRequestId;
    State = EProximaBossEncounterState::Disabled;
    PendingRequestId.Invalidate();
    PendingAbilityId = NAME_None;
    PendingTarget.Reset();
    SetEvent(OutOutput, EProximaBossEncounterEventKind::Disabled,
        NAME_None, CancelledRequestId);
}

UProximaBossEncounterComponent::UProximaBossEncounterComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickInterval = 0.1f;
    SetIsReplicatedByDefault(false);
}

bool UProximaBossEncounterComponent::ConfigureOnServer(
    const FProximaBossEncounterDefinition& Definition, const FGuid& InRaidId,
    const FGuid& InBossEntityId, FProximaBossEncounterPolicies Policies)
{
    if (bConfigurationAttempted)
    {
        return false;
    }
    bConfigurationAttempted = true;

    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    AProximaGameMode* GameMode = World ? World->GetAuthGameMode<AProximaGameMode>() : nullptr;
    UProximaHealthComponent* Health = IsValid(Owner)
        ? Owner->FindComponentByClass<UProximaHealthComponent>() : nullptr;
    FString Failure;
    if (!IsValid(Owner) || !Owner->HasAuthority() || !World || World->GetNetMode() == NM_Client ||
        !GameMode || !Policies.IsBound() || !Definition.IsValid(&Failure) ||
        !InRaidId.IsValid() || !InBossEntityId.IsValid() ||
        !IsValid(Health) || !Health->HasAuthoritativeHealthPolicy() ||
        !Health->HasDamageEligibilityOnServer() || !Health->HasLethalDamageCommitOnServer() ||
        Health->IsEliminated() || !FMath::IsFinite(Health->GetMaxHealth()) ||
        Health->GetMaxHealth() <= 0.0f || !FMath::IsFinite(Health->GetHealth()) ||
        Health->GetHealth() <= 0.0f)
    {
        return false;
    }

    AProximaGameState* RaidState = World->GetGameState<AProximaGameState>();
    FGuid ActiveRaidId;
    if (!RaidState || RaidState->RaidPhase != EProximaRaidPhase::Active ||
        !RaidState->RaidInstanceId.TryToGuid(ActiveRaidId) || ActiveRaidId != InRaidId ||
        !Policies.IdentityAuthorization.Execute(InRaidId, Definition.BossId, InBossEntityId))
    {
        return false;
    }

    if (!Machine.ConfigureOnServer(Definition, InRaidId, InBossEntityId, true))
    {
        return false;
    }
    BoundGameMode = GameMode;
    BoundHealth = Health;
    BoundPolicies = MoveTemp(Policies);
    RaidId = InRaidId;
    BossEntityId = InBossEntityId;
    BossId = Definition.BossId;
    MaxCandidates = Definition.MaxCandidates;
    bConfigured = true;
    return true;
}

bool UProximaBossEncounterComponent::HasActiveRaidOnServer() const
{
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    const AProximaGameMode* GameMode = BoundGameMode.Get();
    const UProximaHealthComponent* Health = BoundHealth.Get();
    const AProximaGameState* RaidState = World ? World->GetGameState<AProximaGameState>() : nullptr;
    FGuid ActiveRaidId;
    return bConfigured && IsValid(Owner) && Owner->HasAuthority() && World &&
        World->GetNetMode() != NM_Client && IsValid(GameMode) &&
        GameMode == World->GetAuthGameMode<AProximaGameMode>() &&
        IsValid(Health) && Health->HasAuthoritativeHealthPolicy() &&
        Health->HasDamageEligibilityOnServer() && Health->HasLethalDamageCommitOnServer() &&
        RaidState && RaidState->RaidPhase == EProximaRaidPhase::Active &&
        RaidState->RaidInstanceId.TryToGuid(ActiveRaidId) && ActiveRaidId == RaidId &&
        BoundPolicies.IdentityAuthorization.IsBound() &&
        BoundPolicies.IdentityAuthorization.Execute(RaidId, BossId, BossEntityId);
}

bool UProximaBossEncounterComponent::CollectFrameOnServer(FProximaBossEncounterFrame& OutFrame)
{
    if (!HasActiveRaidOnServer() || !BoundPolicies.TargetProvider.IsBound())
    {
        return false;
    }
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    AProximaGameMode* GameMode = BoundGameMode.Get();
    UProximaHealthComponent* Health = BoundHealth.Get();
    if (!IsValid(Owner) || !World || !IsValid(GameMode) || !IsValid(Health))
    {
        return false;
    }

    const float MaxHealth = Health->GetMaxHealth();
    const float CurrentHealth = Health->GetHealth();
    if (!FMath::IsFinite(MaxHealth) || MaxHealth <= 0.0f ||
        !FMath::IsFinite(CurrentHealth) || CurrentHealth < 0.0f ||
        CurrentHealth > MaxHealth)
    {
        return false;
    }

    OutFrame.ServerTimeSeconds = World->GetTimeSeconds();
    OutFrame.FrameSequence = ++FrameSequence;
    OutFrame.HealthFraction = CurrentHealth / MaxHealth;
    if (CurrentHealth <= 0.0f)
    {
        return true;
    }

    TArray<FProximaBossTargetCandidate> Candidates =
        BoundPolicies.TargetProvider.Execute(RaidId);
    if (Candidates.Num() > MaxCandidates)
    {
        return false;
    }
    TSet<const AActor*> SeenTargets;
    for (const FProximaBossTargetCandidate& Candidate : Candidates)
    {
        AActor* Target = Candidate.Actor.Get();
        const APawn* TargetPawn = Cast<APawn>(Target);
        if (!IsValid(Target) || !TargetPawn || Target->GetWorld() != World ||
            !Target->HasAuthority() || !Candidate.bServerVisible ||
            SeenTargets.Contains(Target) || !GameMode->IsActiveParticipant(TargetPawn))
        {
            continue;
        }
        const FVector OwnerLocation = Owner->GetActorLocation();
        const FVector TargetLocation = Target->GetActorLocation();
        if (OwnerLocation.ContainsNaN() || TargetLocation.ContainsNaN())
        {
            continue;
        }
        FProximaBossTargetCandidate ValidatedCandidate;
        ValidatedCandidate.Actor = Target;
        ValidatedCandidate.DistanceCm = FVector::Distance(OwnerLocation, TargetLocation);
        ValidatedCandidate.bServerVisible = true;
        if (!FMath::IsFinite(ValidatedCandidate.DistanceCm))
        {
            continue;
        }
        SeenTargets.Add(Target);
        OutFrame.Targets.Add(MoveTemp(ValidatedCandidate));
    }
    if (OutFrame.Targets.Num() > MaxCandidates)
    {
        return false;
    }
    return true;
}

void UProximaBossEncounterComponent::PublishEventOnServer(
    const FProximaBossEncounterOutput& Output)
{
    if (Output.Event.EventSequence != 0 && BoundPolicies.Presentation.IsBound() &&
        IsValid(GetOwner()) && GetOwner()->HasAuthority())
    {
        BoundPolicies.Presentation.Execute(Output.Event);
    }
}

void UProximaBossEncounterComponent::TickComponent(float DeltaTime, ELevelTick TickType,
    FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    if (!bConfigured || Machine.GetState() == EProximaBossEncounterState::Defeated)
    {
        SetComponentTickEnabled(false);
        return;
    }
    if (!HasActiveRaidOnServer())
    {
        DisableOnServer();
        return;
    }

    const double StartTime = FPlatformTime::Seconds();
    FProximaBossEncounterFrame Frame;
    if (!CollectFrameOnServer(Frame))
    {
        ++Metrics.RejectedFrames;
        return;
    }

    FProximaBossEncounterOutput Output;
    if (!Machine.AdvanceOnServer(Frame, true, Output))
    {
        ++Metrics.RejectedFrames;
        return;
    }
    ++Metrics.ServerFrames;
    Metrics.CandidateCount += static_cast<uint64>(Frame.Targets.Num());
    if (Output.bPhaseChanged)
    {
        ++Metrics.PhaseChanges;
    }
    PublishEventOnServer(Output);
    if (Output.bActionRequested)
    {
        ++Metrics.ActionRequests;
        const bool bAccepted = BoundPolicies.ActionExecutor.IsBound() &&
            BoundPolicies.ActionExecutor.Execute(Output.ActionIntent);
        if (!bAccepted)
        {
            ++Metrics.RejectedActionRequests;
            FProximaBossEncounterOutput Resolution;
            const double ResolutionTime = GetWorld() ? GetWorld()->GetTimeSeconds() : Frame.ServerTimeSeconds;
            if (Machine.ResolveActionOnServer(Output.ActionIntent.RequestId,
                Output.ActionIntent.ActionSequence, false, ResolutionTime, true, Resolution))
            {
                ++Metrics.ActionResolutions;
                PublishEventOnServer(Resolution);
            }
        }
    }
    if (Output.bDefeated)
    {
        bConfigured = false;
        SetComponentTickEnabled(false);
    }
    const double ElapsedMilliseconds = (FPlatformTime::Seconds() - StartTime) * 1000.0;
    Metrics.TotalTickMilliseconds += ElapsedMilliseconds;
    Metrics.MaximumTickMilliseconds = FMath::Max(Metrics.MaximumTickMilliseconds, ElapsedMilliseconds);
}

bool UProximaBossEncounterComponent::ResolveActionOnServer(const FGuid& RequestId,
    uint64 ActionSequence, bool bAccepted)
{
    if (!HasActiveRaidOnServer())
    {
        if (IsValid(GetOwner()) && GetOwner()->HasAuthority())
        {
            ++Metrics.RejectedActionReceipts;
        }
        return false;
    }
    const UWorld* World = GetWorld();
    if (!World)
    {
        ++Metrics.RejectedActionReceipts;
        return false;
    }
    FProximaBossEncounterOutput Output;
    if (!Machine.ResolveActionOnServer(RequestId, ActionSequence, bAccepted,
        World->GetTimeSeconds(), true, Output))
    {
        ++Metrics.RejectedActionReceipts;
        return false;
    }
    ++Metrics.ActionResolutions;
    PublishEventOnServer(Output);
    return true;
}

void UProximaBossEncounterComponent::DisableOnServer()
{
    FProximaBossEncounterOutput Output;
    Machine.DisableOnServer(IsValid(GetOwner()) && GetOwner()->HasAuthority(), Output);
    PublishEventOnServer(Output);
    bConfigured = false;
    SetComponentTickEnabled(false);
}

void UProximaBossEncounterComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    DisableOnServer();
    BoundPolicies = FProximaBossEncounterPolicies();
    BoundGameMode.Reset();
    BoundHealth.Reset();
    Super::EndPlay(EndPlayReason);
}
