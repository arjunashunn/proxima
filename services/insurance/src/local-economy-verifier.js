// This adapter reads the actual local Economy store. It is not a remote receipt
// verifier: production composition needs an authenticated independent authority.
export function createLocalEconomyVerifier({ store, authorityId }) {
  if (typeof store?.read !== 'function' || typeof authorityId !== 'string' || !authorityId) {
    throw new TypeError('economy store and authority identity required');
  }
  return Object.freeze({
    verify({ request, receipt }) {
      const operation = store.read().getOperation(request.idempotency_key);
      if (!operation || operation.direction !== 'DEBIT' || operation.authority_id !== authorityId
        || operation.schema_version !== request.schema_version) return false;
      const requestFields = ['idempotency_key', 'account_id', 'currency_id', 'policy_id',
        'policy_revision', 'amount_minor', 'source_reference'];
      const receiptFields = ['operation_id', 'status', 'code', 'account_id', 'currency_id',
        'amount_minor', 'balance_minor', 'policy_id', 'policy_revision', 'payload_digest'];
      return requestFields.every(key => operation[key] === request[key])
        && receiptFields.every(key => operation[key] === receipt[key])
        && ((operation.status === 'COMMITTED' && receipt.ok === true && operation.code === null)
          || (operation.status === 'REJECTED' && receipt.ok === false && typeof operation.code === 'string'));
    },
  });
}
