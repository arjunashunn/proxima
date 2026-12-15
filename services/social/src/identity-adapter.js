export function createSocialIdentityAdapter({ sessionIdentity, ids }) {
  if (typeof sessionIdentity?.validateProviderIdentity !== 'function'
    || typeof ids?.validate !== 'function') {
    throw new TypeError('session identity and canonical ID validation are required');
  }
  const isCanonicalAccount = (accountId) => {
    if (typeof accountId !== 'string') return false;
    const valid = ids.validate('account', accountId);
    if (typeof valid !== 'boolean') throw new TypeError('canonical ID validation must return a boolean');
    return valid;
  };
  return Object.freeze({
    authenticate(credential) {
      const result = sessionIdentity.validateProviderIdentity(credential);
      if (!result || typeof result.ok !== 'boolean') {
        throw new TypeError('session identity returned an invalid synchronous response');
      }
      if (!result.ok) {
        if (typeof result.reason !== 'string') {
          throw new TypeError('session identity returned an invalid denial');
        }
        if (result.reason === 'IDENTITY_UNAVAILABLE') throw new Error('identity service unavailable');
        return { ok: false };
      }
      if (typeof result.principal?.accountId !== 'string'
        || !isCanonicalAccount(result.principal.accountId)) {
        throw new TypeError('session identity returned an invalid canonical account');
      }
      const { accountId, sessionId, identityRevision, sessionExpiresAt, permissions, roles } = result.principal;
      if (typeof sessionId !== 'string' || ids.validate('session', sessionId) !== true
        || !(typeof identityRevision === 'string' && identityRevision.length > 0
          || Number.isSafeInteger(identityRevision) && identityRevision >= 0)
        || !Number.isSafeInteger(sessionExpiresAt) || sessionExpiresAt < 0
        || !Array.isArray(permissions) || !permissions.every((entry) => typeof entry === 'string')
        || !Array.isArray(roles) || !roles.every((entry) => typeof entry === 'string')) {
        throw new TypeError('session identity returned an invalid session principal');
      }
      return { ok: true, principal: {
        accountId, sessionId, identityRevision, sessionExpiresAt,
        permissions: [...permissions], roles: [...roles],
      } };
    },
    validateAccountId(accountId) {
      return isCanonicalAccount(accountId);
    },
  });
}
