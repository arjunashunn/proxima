import { generateKeyPairSync, sign, verify } from 'node:crypto';
import { createIdentity } from '../src/index.js';
import { InMemoryTestSessions } from '../src/testing/inMemorySessions.js';

// Ephemeral test-only keys; no fixed secrets, credentials, or selected live provider.
const { publicKey, privateKey } = generateKeyPairSync('ed25519');
export const testSigner = {
  sign: (body) => sign(null, Buffer.from(body), privateKey).toString('base64url'),
  verify: (body, signature) => verify(null, Buffer.from(body), publicKey, Buffer.from(signature, 'base64url'))
};

export function fixture(overrides = {}) {
  let n = 0;
  const clock = { value: 1000, now() { return this.value; } };
  const ids = {
    next: (kind) => `${kind}_${++n}`,
    validate: (kind, value) => new RegExp(`^${kind}_[a-z0-9]+$`).test(value)
  };
  const session = {
    schemaVersion: 1, sessionId: 'session_one', accountId: 'account_one', characterId: 'character_one',
    partyId: null, sessionState: 'ACTIVE', accountState: 'ACTIVE', expiresAt: 10000,
    identityRevision: 1, permissions: ['raid:admit'], roles: [],
    providerIdentity: { issuer: 'test-issuer', subject: 'test-subject', tenant: null }
  };
  const sessions = new InMemoryTestSessions();
  sessions.setSession(session);
  const evidence = {
    ok: true, schemaVersion: 1, sessionId: session.sessionId,
    ...session.providerIdentity, expiresAt: 9000
  };
  const provider = { verify: () => evidence };
  const binding = {
    accountId: session.accountId, characterId: session.characterId, sessionId: session.sessionId,
    partyId: null, allocationId: 'allocation_one', raidInstanceId: 'raid_one',
    participantId: 'participant_one', serverId: 'server_one', serverAudience: 'test-raid-server',
    leaseVersion: 1, raidConfigVersion: 'raid-v1', matchmakingPolicyVersion: 'policy-v1'
  };
  const allocation = { schemaVersion: 1, ...binding, state: 'ADMISSION_PENDING', expiresAt: 5000, identityRevision: 1 };
  const allocations = { resolveAdmission: () => allocation };
  const config = { maxGrantTtlMs: 2000, supportedRaidConfigVersions: ['raid-v1'], supportedPolicyVersions: ['policy-v1'] };
  const ports = { provider, sessions, allocations, signer: testSigner, clock, ids, config, ...overrides };
  const identity = createIdentity(ports);
  const issue = (changes = {}) => identity.issueAdmissionClaim({ schemaVersion: 1, ...binding, ttlMs: 1000, ...changes });
  const redeem = (token, changes = {}) => identity.verifyAdmissionClaim({ schemaVersion: 1, ...binding, token, ...changes });
  return { identity, session, sessions, evidence, allocation, clock, binding, issue, redeem, ports };
}

export function rewriteToken(token, change) {
  const claims = JSON.parse(Buffer.from(token.split('.')[0], 'base64url').toString('utf8'));
  change(claims);
  const body = Buffer.from(JSON.stringify(claims)).toString('base64url');
  return `${body}.${testSigner.sign('proxima:raid-admission:v1:' + body)}`;
}
