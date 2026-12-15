const text = (value) => typeof value === 'string' && value.length > 0
  && value.length <= 512 && value.trim() === value;

function isRequest(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value)
    && Object.keys(value).length === 3
    && ['allocationId', 'accountId', 'peerAccountId'].every((key) =>
      Object.hasOwn(value, key) && text(value[key]))
    && value.accountId !== value.peerAccountId;
}

function synchronous(value) {
  if (value && typeof value.then === 'function') {
    Promise.resolve(value).catch(() => {});
    throw new TypeError('voice pair dependencies must be synchronous');
  }
  return value;
}

/**
 * Trusted server-only voice integration. This is a privacy conjunct, not a grant.
 */
export function createLocalVoicePairCheck({ decision, serviceContext, assignment, onError } = {}) {
  if (typeof decision?.mayCommunicate !== 'function'
    || serviceContext === undefined || serviceContext === null
    || typeof assignment?.resolve !== 'function' || typeof onError !== 'function') {
    throw new TypeError('decision, authenticated service context, assignment resolver and error reporter are required');
  }
  return Object.freeze({
    check(request) {
      try {
        if (!isRequest(request)) return { allowed: false };
        const current = synchronous(assignment.resolve({
          serviceContext, allocationId: request.allocationId,
        }));
        if (!current || current.state !== 'ACTIVE' || current.allocationId !== request.allocationId
          || !text(current.serverId) || !Number.isSafeInteger(current.leaseVersion)
          || current.leaseVersion < 1) return { allowed: false };
        const allowed = synchronous(decision.mayCommunicate({
          serviceContext,
          binding: {
            allocationId: request.allocationId,
            serverId: current.serverId,
            leaseVersion: current.leaseVersion,
            accountIdA: request.accountId,
            accountIdB: request.peerAccountId,
          },
        }));
        if (typeof allowed !== 'boolean') throw new TypeError('voice pair decision must be a boolean');
        return { allowed };
      } catch (error) {
        try { onError(error); } catch { /* Deny even if the private reporter fails. */ }
        return { allowed: false };
      }
    },
  });
}
