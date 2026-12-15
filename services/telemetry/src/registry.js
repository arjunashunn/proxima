const envelopeFields = {
  event_id: { type: 'string', required: true, format: 'opaque-id' },
  event_name: { type: 'string', required: true, format: 'event-name' },
  envelope_version: { type: 'integer', required: true, const: 1 },
  event_version: { type: 'integer', required: true },
  event_time: { type: 'string', required: true, format: 'date-time' },
  emitted_by: { type: 'string', required: true, format: 'token' },
  sequence_id: { type: 'string', required: false, format: 'opaque-id' },
  correlation_ids: { type: 'array', required: true, items: { type: 'string', format: 'opaque-id' } },
  raid_instance_id: { type: 'string', required: false, format: 'opaque-id' },
  participant_id: { type: 'string', required: false, format: 'opaque-id' },
  allocation_id: { type: 'string', required: false, format: 'opaque-id' },
  settlement_id: { type: 'string', required: false, format: 'opaque-id' },
  server_id: { type: 'string', required: false, format: 'opaque-id' },
  privacy_class: { type: 'string', required: true, format: 'token' },
  payload: { type: 'object', required: true }
};

const payloadFieldDefinitions = {
  state: { type: 'string', format: 'token' },
  result_class: { type: 'string', format: 'token' },
  error_class: { type: 'string', format: 'token' },
  reason_class: { type: 'string', format: 'token' },
  retry_count: { type: 'integer', minimum: 0 },
  capacity: { type: 'integer', minimum: 0 },
  count: { type: 'integer', minimum: 0 }
};

const familyPayloadFields = {
  queue: ['state', 'result_class', 'error_class'],
  matchmaking: ['state', 'result_class', 'error_class'],
  raid: ['state', 'result_class', 'error_class', 'reason_class'],
  settlement: ['state', 'result_class', 'error_class', 'retry_count'],
  server: ['state', 'result_class', 'error_class', 'capacity', 'count'],
  authorization: ['error_class', 'reason_class'],
  request: ['error_class', 'reason_class'],
  event: ['error_class', 'reason_class', 'retry_count'],
  recovery: ['state', 'result_class', 'error_class', 'retry_count'],
  crash: ['error_class', 'reason_class']
};

const families = {
  'queue.ticket_created': 'Matchmaking and Dedicated Server Operations',
  'queue.ticket_cancelled': 'Matchmaking and Dedicated Server Operations',
  'queue.ticket_expired': 'Matchmaking and Dedicated Server Operations',
  'matchmaking.matched': 'Matchmaking and Dedicated Server Operations',
  'matchmaking.allocation_created': 'Matchmaking and Dedicated Server Operations',
  'matchmaking.allocation_released': 'Matchmaking and Dedicated Server Operations',
  'matchmaking.allocation_failed': 'Matchmaking and Dedicated Server Operations',
  'raid.instance_created': 'Raid and Extraction Lifecycle',
  'raid.participant_entered': 'Raid and Extraction Lifecycle',
  'raid.participant_left': 'Raid and Extraction Lifecycle',
  'raid.phase_changed': 'Raid and Extraction Lifecycle',
  'raid.terminal_result_created': 'Raid and Extraction Lifecycle',
  'raid.aborted': 'Raid and Extraction Lifecycle',
  'raid.extraction_started': 'Raid and Extraction Lifecycle',
  'raid.extraction_cancelled': 'Raid and Extraction Lifecycle',
  'raid.extraction_completed': 'Raid and Extraction Lifecycle',
  'raid.combat_terminal_result': 'Combat Framework and Raid/Extraction',
  'raid.participant_disconnected': 'Networking, Raid/Extraction',
  'raid.participant_reconnected': 'Networking, Raid/Extraction',
  'settlement.request_received': 'Inventory, Loot/Rewards, Persistence',
  'settlement.state_changed': 'Inventory, Loot/Rewards, Persistence',
  'settlement.pending': 'Inventory, Loot/Rewards, Persistence',
  'settlement.committed': 'Inventory, Loot/Rewards, Persistence',
  'settlement.rejected': 'Inventory, Loot/Rewards, Persistence',
  'settlement.reconciliation_started': 'Inventory, Loot/Rewards, Persistence',
  'settlement.reconciliation_completed': 'Inventory, Loot/Rewards, Persistence',
  'server.registered': 'Dedicated Server Operations',
  'server.heartbeat': 'Dedicated Server Operations',
  'server.health_changed': 'Dedicated Server Operations',
  'server.capacity_changed': 'Dedicated Server Operations',
  'server.stop_requested': 'Dedicated Server Operations',
  'server.stop_completed': 'Dedicated Server Operations',
  'server.terminal_reported': 'Dedicated Server Operations',
  'authorization.request_rejected': 'Identity and owning subsystem as applicable',
  'request.invalid': 'Owning subsystem',
  'event.delivery_failed': 'Telemetry and Analytics',
  'event.quarantined': 'Telemetry and Analytics',
  'recovery.raid_or_result_recovered': 'Telemetry and Analytics',
  'crash.report_received': 'Diagnostics and Crash Reporting'
};

function freezeSchema(schema) {
  for (const definition of Object.values(schema.payloadFields)) Object.freeze(definition);
  Object.freeze(schema.payloadFields);
  return Object.freeze(schema);
}

export const ENVELOPE_VERSION = 1;
for (const definition of Object.values(envelopeFields)) {
  if (definition.items) Object.freeze(definition.items);
  Object.freeze(definition);
}
export const ENVELOPE_FIELDS = Object.freeze(envelopeFields);

export const EVENT_SCHEMAS = Object.freeze(Object.fromEntries(
  Object.entries(families).map(([name, owner]) => {
    const family = name.split('.')[0];
    const payloadFields = Object.fromEntries(
      familyPayloadFields[family].map((field) => [field, payloadFieldDefinitions[field]])
    );
    return [name, freezeSchema({
      eventName: name,
      envelopeVersion: ENVELOPE_VERSION,
      eventVersion: 1,
      owner,
      purpose: 'Operational or product diagnosis; telemetry is non-authoritative.',
      producer: owner,
      consumer: 'Telemetry and Analytics; owner-approved consumers only.',
      privacyClass: 'Producer-supplied bounded classification; approval remains owner-gated.',
      approvalState: 'proposed',
      retentionPolicy: 'Not approved; retention decision required before storage.',
      payloadFields
    })];
  })
));



