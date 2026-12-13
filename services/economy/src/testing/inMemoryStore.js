import { sha256, transferLeg } from '../service.js';

const clone = (value) => structuredClone(value);
const scope = (accountId, currencyId) => `${accountId}\u0000${currencyId}`;

function createView(state, writable, valid = () => true) {
  const check = () => {
    if (!valid()) throw new Error('economy transaction view expired');
  };
  const write = (fn) => (...args) => {
    check();
    if (!writable) throw new Error('read-only economy store view');
    return fn(...args);
  };
  const read = (fn) => (...args) => { check(); return fn(...args); };
  const appendAudit = (entry) => {
    const previous = state.audit.at(-1)?.hash ?? 'GENESIS';
    const body = { sequence: state.audit.length + 1, ...clone(entry), previous_hash: previous };
    state.audit.push({ ...body, hash: sha256(JSON.stringify(body)) });
  };
  return {
    getOperation: read((key) => {
      const operation = state.operations.get(key);
      return operation && clone(operation);
    }),
    getBalance: read((accountId, currencyId) => state.balances.get(scope(accountId, currencyId)) ?? 0),
    commitRejected: write((operation, audit) => {
      if (state.operations.has(operation.idempotency_key)) throw new Error('duplicate economy operation');
      state.operations.set(operation.idempotency_key, clone(operation));
      appendAudit(audit);
    }),
    commitCommitted: write((operation, entry, balanceMinor, audit) => {
      if (state.operations.has(operation.idempotency_key)) throw new Error('duplicate economy operation');
      const sequence = state.ledger.length + 1;
      state.operations.set(operation.idempotency_key, clone(operation));
      state.ledger.push({ sequence, ...clone(entry) });
      state.balances.set(scope(operation.account_id, operation.currency_id), balanceMinor);
      appendAudit(audit);
    }),
    commitTransfer: write((transfer) => {
      if (state.operations.has(transfer.idempotency_key)) throw new Error('duplicate economy operation');
      state.operations.set(transfer.idempotency_key, clone(transfer));
      if (transfer.status === 'COMMITTED') {
        for (const direction of ['DEBIT', 'CREDIT']) {
          const leg = transferLeg(transfer, direction);
          if (state.operations.has(leg.idempotency_key)) throw new Error('duplicate economy transfer leg');
          state.operations.set(leg.idempotency_key, clone(leg));
          const { schema_version, idempotency_key, payload_digest, status, code, balance_minor, ...entry } = leg;
          state.ledger.push({ sequence: state.ledger.length + 1, ...entry, balance_after_minor: balance_minor });
          state.balances.set(scope(leg.account_id, leg.currency_id), balance_minor);
          appendAudit({ at: transfer.created_at, event: 'ECONOMY_OPERATION_COMMITTED',
            operation_id: leg.operation_id, idempotency_key: leg.idempotency_key, authority_id: leg.authority_id });
        }
      }
      appendAudit({ at: transfer.created_at, event: `ECONOMY_TRANSFER_${transfer.status}`,
        operation_id: transfer.operation_id, transfer });
    }),
    appendAudit: write(appendAudit),
    listLedger: read(({ accountId, currencyId } = {}) => state.ledger
      .filter((entry) => (accountId === undefined || entry.account_id === accountId)
        && (currencyId === undefined || entry.currency_id === currencyId))
      .map(clone)),
    listAudit: read(() => state.audit.map(clone)),
  };
}

export function createInMemoryStore() {
  let state = { operations: new Map(), balances: new Map(), ledger: [], audit: [] };
  let active = false;
  const copy = (value) => ({
    operations: new Map([...value.operations].map(([key, record]) => [key, clone(record)])),
    balances: new Map(value.balances),
    ledger: value.ledger.map(clone),
    audit: value.audit.map(clone),
  });
  return {
    transaction(callback) {
      if (active) throw new Error('nested economy transactions are not supported');
      if (typeof callback !== 'function' || callback.constructor?.name === 'AsyncFunction') {
        throw new TypeError('economy transaction callback must be synchronous');
      }
      active = true;
      const working = copy(state);
      let live = true;
      try {
        const result = callback(createView(working, true, () => live));
        if (result && typeof result.then === 'function') {
          if (result instanceof Promise) result.catch(() => {});
          throw new TypeError('economy transaction callback must be synchronous');
        }
        live = false;
        state = working;
        return result;
      } finally {
        live = false;
        active = false;
      }
    },
    read() {
      if (active) throw new Error('use the economy transaction view inside transactions');
      return createView(copy(state), false);
    },
  };
}
