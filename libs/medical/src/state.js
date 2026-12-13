import { MEDICAL_SCHEMA_VERSION, assertSchemaVersion, deepFreeze, id } from './common.js';
import { validateState } from './internal.js';

export function createMedicalState({ raidInstanceId, participantId, schemaVersion = MEDICAL_SCHEMA_VERSION } = {}) {
  assertSchemaVersion(schemaVersion);
  id(raidInstanceId, 'raidInstanceId');
  id(participantId, 'participantId');
  return deepFreeze({
    schemaVersion,
    raidInstanceId,
    participantId,
    revision: 0,
    sequence: 0,
    lastServerSequence: 0,
    terminalStatus: null,
    injuries: {},
    treatments: {},
    combatEvents: {},
    operations: {},
  });
}

export function getMedicalView(state) {
  validateState(state);
  return deepFreeze({
    raidInstanceId: state.raidInstanceId,
    participantId: state.participantId,
    revision: state.revision,
    sequence: state.sequence,
    terminalStatus: state.terminalStatus,
    injuries: Object.values(state.injuries).map(injury => ({
      injuryId: injury.injuryId,
      definitionId: injury.definitionId,
      definitionVersion: injury.definitionVersion,
      presentationKey: injury.presentationKey,
      status: injury.status,
    })),
    treatments: Object.values(state.treatments).map(action => ({
      actionId: action.actionId,
      injuryId: action.injuryId,
      treatmentId: action.treatmentId,
      treatmentVersion: action.treatmentVersion,
      status: action.status,
      startedAt: action.startedAt,
      completesAt: action.completesAt,
      completedAt: action.completedAt,
      interruptionReason: action.interruptionReason,
    })),
  });
}
