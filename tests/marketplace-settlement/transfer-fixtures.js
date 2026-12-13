import { createEconomyService } from '../../services/economy/src/index.js';
import { clock } from './fixtures.js';

export const transferRequest = {
  schema_version: '1', idempotency_key: 'transfer-1', from_account_id: 'payer',
  to_account_id: 'payee', currency_id: 'credits', policy_id: 'payment',
  policy_revision: '1', amount_minor: 70, source_reference: 'verified:payment-intent',
};
export const grantRequest = {
  schema_version: '1', idempotency_key: 'grant', account_id: 'payer', currency_id: 'credits',
  policy_id: 'grant', policy_revision: '1', amount_minor: 100, source_reference: 'verified:grant',
};

export function transferService(store, overrides = {}) {
  return createEconomyService({
    store, clock, currencies: [{ currency_id: 'credits', max_balance_minor: 1000 }],
    policies: [{
      policy_id: 'grant', revision: '1', direction: 'CREDIT', currency_id: 'credits',
      max_amount_minor: 1000, permission: 'economy.issue', allowed_principal_kinds: ['grant_service'],
    }, {
      policy_id: 'spend', revision: '1', direction: 'DEBIT', currency_id: 'credits',
      max_amount_minor: 1000, permission: 'economy.spend', allowed_principal_kinds: ['payment_service'],
    }],
    transferPolicies: [{
      policy_id: 'payment', revision: '1', currency_id: 'credits', max_amount_minor: 500,
      permission: 'economy.transfer', allowed_principal_kinds: ['payment_service'],
    }],
    authenticator: {
      authenticate: (credential) => ['grant', 'payment', 'other-service', 'client'].includes(credential)
        ? { trusted: true, id: credential,
          kind: credential === 'client' ? 'player' : credential === 'grant' ? 'grant_service' : 'payment_service',
          permissions: ['economy.issue', 'economy.spend', 'economy.transfer'] } : null,
    },
    authorizer: {
      authorize: ({ principal, operation }) => ({
        allowed: operation.operation_type === 'TRANSFER'
          ? ['payment', 'other-service'].includes(principal.id)
            && operation.from_account_id === 'payer' && operation.to_account_id === 'payee'
            && operation.source_reference === transferRequest.source_reference
          : principal.id === 'grant' && operation.source_reference === 'verified:grant',
      }),
    },
    ...overrides,
  });
}
