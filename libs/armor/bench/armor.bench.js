import { performance } from 'node:perf_hooks';
import { createArmorItem, createArmorState, resolveArmorProtection } from '../src/index.js';

const item = createArmorItem({
  instanceId: 'bench-armor',
  definitionId: 'bench-definition',
  definitionVersion: 'bench-v1',
  location: { kind: 'Slot', slotId: 'BenchSlot' },
});
const state = createArmorState({ raidInstanceId: 'bench-raid', participantId: 'bench-player', items: [item] });
const context = {
  serverAuthorized: true,
  raidInstanceId: 'bench-raid',
  participantId: 'bench-player',
  raidStatus: 'Active',
  participantStatus: 'InRaid',
};
const config = {
  hitRegionMappings: { BenchRegion: ['BenchSlot'] },
  itemDefinitions: { 'bench-definition': { definitionVersion: 'bench-v1', compatibleSlots: ['BenchSlot'] } },
  protectionPolicy: { mode: 'NoMitigation', policyVersion: 'bench-v1' },
};

const iterations = 500;
const started = performance.now();
let resolved = state;
for (let index = 0; index < iterations; index += 1) {
  resolved = resolveArmorProtection(resolved, {
    operationId: `bench-${index}`,
    combatTransactionId: `bench-hit-${index}`,
    canonicalHitRegion: 'BenchRegion',
    targetParticipantId: 'bench-player',
    hitAccepted: true,
    serverSequence: index,
  }, context, config).state;
}
const elapsedMs = performance.now() - started;
console.log(`armor resolution ${iterations} iterations: ${elapsedMs.toFixed(2)} ms`);
