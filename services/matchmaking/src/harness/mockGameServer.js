import { SCHEMA_VERSION } from '../config.js';

/**
 * Test double for a dedicated raid server. Talks to the matchmaking facade
 * in-process and applies its own fail-closed checks before admitting anyone.
 */
export class MockGameServer {
  #mm;
  #seq = 0;
  #lease = null;
  #assigned = null;
  #silent = false;
  admitted = new Map();
  decisions = [];

  constructor({ matchmaking, serverId, credential, buildId = 'build-test', endpoint = `mock://${serverId}`, raidConfigVersions, policyVersions }) {
    this.#mm = matchmaking;
    this.serverId = serverId;
    this.credential = credential;
    this.buildId = buildId;
    this.endpoint = endpoint;
    this.capabilities = { raidConfigVersions, policyVersions };
  }

  get leaseVersion() {
    return this.#lease;
  }

  start() {
    const s = this.#mm.servers.register({
      schemaVersion: SCHEMA_VERSION, serverId: this.serverId, credential: this.credential,
      buildId: this.buildId, endpoint: this.endpoint, capabilities: this.capabilities
    });
    this.#lease = s.leaseVersion;
    this.#seq = 0;
    this.#assigned = null;
    this.admitted.clear();
    this.#silent = false;
    return s;
  }

  heartbeat({ processState = 'READY', healthState = 'HEALTHY' } = {}) {
    if (this.#silent) return null;
    return this.#mm.servers.heartbeat({
      schemaVersion: SCHEMA_VERSION, serverId: this.serverId, credential: this.credential, leaseVersion: this.#lease, sequence: ++this.#seq,
      processState, healthState, allocationId: this.#assigned
    });
  }

  reportReady() {
    return this.heartbeat({ processState: 'READY', healthState: 'HEALTHY' });
  }

  // Simulates a crash: no further heartbeats are sent.
  crash() {
    this.#silent = true;
  }

  // Validates the lease and, on success, reports the raid world ready for admission.
  acceptAllocation(allocationId) {
    const a = this.#mm.allocations.acceptAllocation({ allocationId, serverId: this.serverId, credential: this.credential, leaseVersion: this.#lease });
    this.#assigned = allocationId;
    return a;
  }

  admit({ token, sessionId }) {
    const decision = this.#decide(token, sessionId);
    this.decisions.push(decision);
    return decision;
  }

  #decide(token, sessionId) {
    if (!this.#assigned) return { ok: false, reason: 'NO_ASSIGNMENT' };
    const v = this.#mm.allocations.validateAdmission({ token, serverId: this.serverId, credential: this.credential, leaseVersion: this.#lease, allocationId: this.#assigned, sessionId });
    if (!v.ok) return v;
    if (v.allocationId !== this.#assigned) return { ok: false, reason: 'ALLOCATION_MISMATCH' };
    if (this.admitted.has(v.accountId)) return { ok: false, reason: 'DUPLICATE_PARTICIPANT' };
    const allocation = this.#mm.allocations.confirmAdmission({
      allocationId: v.allocationId, accountId: v.accountId, serverId: this.serverId, credential: this.credential, leaseVersion: this.#lease,
      result: 'ACCEPTED', idempotencyKey: `admit:${v.accountId}`
    });
    this.admitted.set(v.accountId, v.characterId);
    return { ok: true, accountId: v.accountId, allocationState: allocation.state };
  }

  reject(accountId, reason) {
    return this.#mm.allocations.confirmAdmission({
      allocationId: this.#assigned, accountId, serverId: this.serverId, credential: this.credential, leaseVersion: this.#lease,
      result: 'REJECTED', reason, idempotencyKey: `reject:${accountId}`
    });
  }

  // Raid ended and raid-scoped state was reset; the process may take new work.
  finishAndReset() {
    this.#mm.allocations.releaseAllocation({ allocationId: this.#assigned, reason: 'RAID_TERMINAL', idempotencyKey: `release:${this.#assigned}` });
    this.#assigned = null;
    this.admitted.clear();
    return this.reportReady();
  }
}
