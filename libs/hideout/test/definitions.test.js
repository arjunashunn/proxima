import test from 'node:test';
import assert from 'node:assert/strict';
import { HideoutValidationError, createHideoutState, validateHideoutDefinition } from '../src/index.js';
import { createState, definition, limits } from '../support/fixtures.js';

test('validates versioned bounded definitions and initializes immutable state', () => {
  const source = structuredClone(definition);
  const normalized = validateHideoutDefinition(source, limits);
  assert.deepEqual(normalized, definition);
  assert.ok(Object.isFrozen(normalized.upgrades[1].requiredFacilityStages[0]));
  const initial = createState();
  assert.deepEqual(initial.facilities, [
    { facilityId: 'return-point', stageId: 'closed' },
    { facilityId: 'locker', stageId: 'standard' },
  ]);
  source.facilities[0].stages[0] = 'changed';
  assert.equal(normalized.facilities[0].stages[0], 'closed');
  assert.throws(() => createHideoutState({
    hideoutId: '__proto__', ownerId: 'account-1', definition,
  }, limits), HideoutValidationError);
});

test('rejects malformed, oversized, ambiguous, cyclic, and unsupported definitions', () => {
  const sparseStages = [];
  sparseStages.length = 2;
  sparseStages[0] = 'closed';
  const invalidDefinitions = [
    { ...definition, schemaVersion: 2 },
    { ...definition, extra: true },
    { ...definition, facilities: [] },
    { ...definition, facilities: [...definition.facilities, definition.facilities[0]] },
    { ...definition, facilities: [{ ...definition.facilities[0], initialStageId: 'unknown' }] },
    { ...definition, facilities: [{ ...definition.facilities[0], stages: sparseStages }] },
    {
      ...definition,
      upgrades: [{
        ...definition.upgrades[0],
        requiredParticipantIds: ['inventory'],
      }],
    },
    {
      ...definition,
      upgrades: [
        ...definition.upgrades,
        {
          ...definition.upgrades[0],
          upgradeId: 'close-return-point',
          fromStageId: 'open',
          toStageId: 'closed',
        },
      ],
    },
    {
      ...definition,
      upgrades: [{
        ...definition.upgrades[1],
        requiredFacilityStages: [{ facilityId: 'missing', stageId: 'open' }],
      }],
    },
    {
      ...definition,
      upgrades: [{
        ...definition.upgrades[1],
        requiredFacilityStages: [{ facilityId: 'locker', stageId: 'standard' }],
      }],
    },
    {
      ...definition,
      upgrades: [
        {
          ...definition.upgrades[0],
          requiredFacilityStages: [{ facilityId: 'locker', stageId: 'expanded' }],
        },
        definition.upgrades[1],
      ],
    },
  ];
  for (const invalid of invalidDefinitions) {
    assert.throws(() => validateHideoutDefinition(invalid, limits), HideoutValidationError);
  }
  assert.throws(
    () => validateHideoutDefinition(definition, { ...limits, maxUpgrades: 0 }),
    HideoutValidationError,
  );
});
