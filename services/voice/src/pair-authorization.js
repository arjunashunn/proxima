import { isDeepStrictEqual } from 'node:util';
import { createRaidVoiceMemberResolver, synchronous } from './raid-authorization.js';

const text = (value) => typeof value === 'string' && value.length > 0 &&
  value.length <= 512 && value.trim() === value;
const denied = () => ({ ok: false, code: 'VOICE_UNAVAILABLE' });
const sameAssignment = (a, b) => a.allocationId === b.allocationId &&
  a.serverId === b.serverId && a.leaseVersion === b.leaseVersion;

/**
 * Trusted server-only, directional speaker-to-listener check. Not a media capability.
 * connections derives credentials/allocation from independently authenticated live
 * connections. Never expose this to clients or pass their chosen account identities.
 */
export function createRaidVoicePairAuthorization({
  identity, matchmaking, admission, policy, clock, connections, consent, pairPrivacy, lifecycle
} = {}) {
  const members = createRaidVoiceMemberResolver({ identity, matchmaking, admission, policy, clock });
  if (typeof connections?.resolve !== 'function' ||
      typeof consent?.maySend !== 'function' || typeof consent?.mayReceive !== 'function' ||
      typeof pairPrivacy?.check !== 'function' || typeof lifecycle?.subscribe !== 'function') {
    throw new TypeError('Fresh connections, directional consent, social pair policy and lifecycle are required');
  }
  let generation = 0;
  let closed = false;
  let checking = false;
  const invalidate = () => { ++generation; };
  // The trusted host must publish disconnect, block/privacy, consent, logout,
  // moderation, allocation and fenced-lease changes here. No provider is installed.
  const unsubscribe = synchronous(lifecycle.subscribe(invalidate));
  if (typeof unsubscribe !== 'function') throw new TypeError('Lifecycle must return an unsubscribe function');

  function resolve(connectionId) {
    const connection = synchronous(connections.resolve(connectionId));
    if (!connection || connection.state !== 'CONNECTED' ||
        connection.connectionId !== connectionId || !text(connection.credential) ||
        !text(connection.allocationId)) return null;
    const member = members.resolve({
      credential: connection.credential, allocationId: connection.allocationId
    });
    return member.ok === true ? Object.freeze({ ...member.binding, connectionId }) : null;
  }

  return Object.freeze({
    check(request) {
      if (closed || checking) return denied();
      checking = true;
      const observedGeneration = generation;
      try {
        if (!request || typeof request !== 'object' || Array.isArray(request) ||
            Object.keys(request).length !== 2 ||
            !text(request.listenerConnectionId) || !text(request.speakerConnectionId) ||
            request.listenerConnectionId === request.speakerConnectionId) return denied();
        const listener = resolve(request.listenerConnectionId);
        const speaker = resolve(request.speakerConnectionId);
        if (!listener || !speaker || listener.accountId === speaker.accountId ||
            !sameAssignment(listener, speaker)) return denied();
        const direction = Object.freeze({ listener, speaker });
        if (synchronous(consent.maySend(direction)) !== true ||
            synchronous(consent.mayReceive(direction)) !== true) return denied();
        // Mandatory social check; neither a friend list nor a successful join suffices.
        const pair = synchronous(pairPrivacy.check({
          allocationId: listener.allocationId,
          accountId: listener.accountId, peerAccountId: speaker.accountId
        }));
        if (pair?.allowed !== true) return denied();
        // Detect observable changes during the multi-store decision. This is not
        // cross-store atomicity and cannot fence a subsequent external media send.
        if (!isDeepStrictEqual(resolve(request.listenerConnectionId), listener) ||
            !isDeepStrictEqual(resolve(request.speakerConnectionId), speaker) ||
            synchronous(consent.maySend(direction)) !== true ||
            synchronous(consent.mayReceive(direction)) !== true ||
            observedGeneration !== generation || closed) return denied();
        return { ok: true, transport: 'UNAVAILABLE' };
      } catch {
        return denied();
      } finally {
        checking = false;
      }
    },
    invalidate,
    close() {
      if (closed) return;
      closed = true;
      invalidate();
      unsubscribe();
    }
  });
}
