const text = (value) => typeof value === 'string' && value.length > 0 &&
  value.length <= 512 && value.trim() === value;
const time = (value) => Number.isSafeInteger(value) && value >= 0;
const revision = (value) => text(value) || time(value);
const denied = () => ({ ok: false, code: 'VOICE_UNAVAILABLE' });

export function synchronous(value) {
  if (value && typeof value.then === 'function') {
    Promise.resolve(value).catch(() => {});
    throw new TypeError('Voice authority ports must be synchronous');
  }
  return value;
}

/**
 * Internal trusted member lookup. Never serialize its binding to clients.
 */
export function createRaidVoiceMemberResolver({ identity, matchmaking, admission, policy, clock }) {
  if (typeof identity?.validateProviderIdentity !== 'function' ||
      typeof matchmaking?.allocations?.getAllocation !== 'function' ||
      typeof matchmaking?.allocations?.checkSettlementAssignment !== 'function' ||
      typeof admission?.isConnected !== 'function' ||
      typeof policy?.mayJoin !== 'function' || typeof clock?.now !== 'function') {
    throw new TypeError('Voice authorization requires identity, matchmaking, admission, policy and clock');
  }

  return Object.freeze({
    resolve(request) {
      try {
        const { credential, allocationId } = request ?? {};
        if (!text(credential) || !text(allocationId)) return denied();
        const now = clock.now();
        if (!time(now)) return denied();
        const result = synchronous(identity.validateProviderIdentity(credential));
        const p = result?.principal;
        if (result?.ok !== true || !p || p.schemaVersion !== 1 ||
            !text(p.accountId) || !text(p.characterId) || !text(p.sessionId) ||
            !revision(p.identityRevision) || !time(p.sessionExpiresAt) ||
            p.sessionExpiresAt <= now || p.accountState !== 'ACTIVE' ||
            !Array.isArray(p.permissions) || !p.permissions.includes('raid:admit')) return denied();

        const a = synchronous(matchmaking.allocations.getAllocation(allocationId));
        if (!a || a.allocationId !== allocationId || a.state !== 'ACTIVE' ||
            !Array.isArray(a.participantRoster) || !text(a.serverAssignment?.serverId) ||
            !Number.isSafeInteger(a.serverAssignment?.leaseVersion) ||
            a.serverAssignment.leaseVersion < 1 ||
            (a.expiresAt !== null && (!time(a.expiresAt) || a.expiresAt <= now))) return denied();
        const member = a.participantRoster.find((entry) => entry.accountId === p.accountId &&
          entry.characterId === p.characterId && entry.admission === 'ACCEPTED' &&
          entry.identityRevision === p.identityRevision);
        if (!member) return denied();
        const binding = {
          allocationId, accountId: p.accountId, characterId: p.characterId,
          sessionId: p.sessionId, identityRevision: p.identityRevision,
          serverId: a.serverAssignment.serverId, leaseVersion: a.serverAssignment.leaseVersion
        };
        if (synchronous(matchmaking.allocations.checkSettlementAssignment(binding)) !== true ||
            synchronous(admission.isConnected(Object.freeze({ ...binding }))) !== true ||
            synchronous(policy.mayJoin(Object.freeze({ ...binding }))) !== true) return denied();
        return { ok: true, binding: Object.freeze(binding) };
      } catch {
        return denied();
      }
    }
  });
}

/**
 * Trusted in-process control-plane check, not an endpoint or media credential issuer.
 * All dependencies are synchronous, authoritative and must return fresh evidence.
 */
export function createRaidVoiceAuthorization(options) {
  const members = createRaidVoiceMemberResolver(options);
  return Object.freeze({
    check(request) {
      return members.resolve(request).ok === true
        ? { ok: true, transport: 'UNAVAILABLE' } : denied();
    }
  });
}
