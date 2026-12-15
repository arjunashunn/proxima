import { createHash, randomUUID } from 'node:crypto';
import { createGuildMethods } from './guild-service.js';
import { isPairBlocked as isBlocked } from './pair-block.js';

const own = (value, key) => Object.prototype.hasOwnProperty.call(value, key);
const isRecord = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const IDEMPOTENCY_KEY = /^[A-Za-z0-9._:-]{1,128}$/;

class SocialFailure extends Error {
  constructor(code) {
    super(code);
    this.code = code;
  }
}

function requireRecord(value, required, optional = []) {
  if (!isRecord(value)) throw new SocialFailure('INVALID_ARGUMENT');
  const allowed = new Set([...required, ...optional]);
  if (required.some((key) => !own(value, key))
    || Object.keys(value).some((key) => !allowed.has(key))) {
    throw new SocialFailure('INVALID_ARGUMENT');
  }
}

function requireId(value) {
  if (typeof value !== 'string' || value.length < 1 || value.length > 512) {
    throw new SocialFailure('INVALID_ARGUMENT');
  }
}

function requireIdempotencyKey(value) {
  if (typeof value !== 'string' || !IDEMPOTENCY_KEY.test(value)) {
    throw new SocialFailure('INVALID_ARGUMENT');
  }
}

function canonical(value) {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (isRecord(value)) {
    return `{${Object.keys(value).sort()
      .map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
}

function digest(value) {
  return createHash('sha256').update(canonical(value)).digest('hex');
}

function pair(accountA, accountB) {
  return accountA < accountB ? [accountA, accountB] : [accountB, accountA];
}

function nowFrom(clock) {
  const now = clock.now();
  if (!Number.isSafeInteger(now) || now < 0) throw new Error('Invalid trusted clock');
  return now;
}

function errorResult(error) {
  if (error instanceof SocialFailure) return { ok: false, error: { code: error.code } };
  throw error;
}

// Call at the transport boundary only after privately reporting the original error.
export function unexpectedErrorResponse() {
  return { ok: false, error: { code: 'INTERNAL_ERROR' } };
}

export function createSocialService({ store, identity, authorization, clock, ids = { next: () => randomUUID() } }) {
  if (!store || typeof store.transaction !== 'function' || typeof store.read !== 'function'
    || typeof store.close !== 'function') {
    throw new TypeError('store must implement transaction, read, and close');
  }
  if (!identity || typeof identity.authenticate !== 'function'
    || typeof identity.validateAccountId !== 'function') {
    throw new TypeError('identity must implement authenticate and validateAccountId');
  }
  if (!authorization || typeof authorization.authorize !== 'function') {
    throw new TypeError('authorization must implement authorize');
  }
  if (!clock || typeof clock.now !== 'function') throw new TypeError('clock.now is required');
  if (!ids || typeof ids.next !== 'function') throw new TypeError('ids.next is required');

  async function actorFor(context) {
    if (context === undefined || context === null) throw new SocialFailure('UNAUTHENTICATED');
    const result = await identity.authenticate(context);
    if (!result || result.ok !== true || !result.principal || typeof result.principal !== 'object') {
      throw new SocialFailure('UNAUTHENTICATED');
    }
    const accountId = result.principal.accountId;
    if (typeof accountId !== 'string' || accountId.length < 1 || accountId.length > 512) {
      throw new SocialFailure('UNAUTHENTICATED');
    }
    if (await identity.validateAccountId(accountId) !== true) {
      throw new SocialFailure('UNAUTHENTICATED');
    }
    const principal = { accountId };
    for (const key of ['sessionId', 'identityRevision', 'sessionExpiresAt', 'permissions', 'roles']) {
      if (own(result.principal, key)) {
        principal[key] = structuredClone(result.principal[key]);
      }
    }
    return principal;
  }

  async function validateTarget(targetAccountId, actorAccountId) {
    requireId(targetAccountId);
    if (await identity.validateAccountId(targetAccountId) !== true) {
      throw new SocialFailure('NOT_FOUND_OR_HIDDEN');
    }
    if (targetAccountId === actorAccountId) throw new SocialFailure('INVALID_ARGUMENT');
  }

  async function authorize(action, principal, targetAccountId = null, resource = null) {
    const allowed = await authorization.authorize({
      action, actorAccountId: principal.accountId, principal: structuredClone(principal), targetAccountId, resource,
    });
    if (allowed === 'NOT_FOUND_OR_HIDDEN') throw new SocialFailure('NOT_FOUND_OR_HIDDEN');
    if (allowed !== true) throw new SocialFailure('FORBIDDEN');
  }

  function idempotentMutation(db, {
    actorAccountId, idempotencyKey, action, payload, operation,
  }) {
    requireIdempotencyKey(idempotencyKey);
    const payloadDigest = digest(payload);
    const prior = db.prepare(`
      SELECT action, payload_digest, response_json
      FROM social_idempotency WHERE actor_account_id = ? AND idempotency_key = ?
    `).get(actorAccountId, idempotencyKey);
    if (prior) {
      if (prior.action !== action || prior.payload_digest !== payloadDigest) {
        throw new SocialFailure('CONFLICT');
      }
      return JSON.parse(prior.response_json);
    }

    const now = nowFrom(clock);
    const response = operation(db, now);
    db.prepare(`
      INSERT INTO social_idempotency
        (actor_account_id, idempotency_key, action, payload_digest, response_json, created_at)
      VALUES (?, ?, ?, ?, ?, ?)
    `).run(actorAccountId, idempotencyKey, action, payloadDigest, JSON.stringify(response), now);
    return response;
  }

  async function mutate(context, {
    action, targetAccountId = null, resource = null, idempotencyKey, payload, operation,
  }) {
    try {
      const principal = await actorFor(context);
      const actorAccountId = principal.accountId;
      if (targetAccountId !== null) await validateTarget(targetAccountId, actorAccountId);
      await authorize(action, principal, targetAccountId, resource);
      const response = store.transaction((db) => idempotentMutation(db, {
        actorAccountId, idempotencyKey, action, payload,
        operation: (tx, now) => operation(tx, now, actorAccountId),
      }));
      return { ok: true, ...response };
    } catch (error) {
      return errorResult(error);
    }
  }

  async function read(context, action, query, resource = null) {
    try {
      const principal = await actorFor(context);
      await authorize(action, principal, null, resource);
      const result = store.read((db) => query(db, principal.accountId));
      return { ok: true, ...result };
    } catch (error) {
      return errorResult(error);
    }
  }

  return Object.freeze({
    ...createGuildMethods({ mutate, read, requireRecord, requireId, errorResult, SocialFailure, isBlocked, ids }),
    createFriendRequest(context, input) {
      try {
        requireRecord(input, ['recipientAccountId', 'idempotencyKey']);
        requireId(input.recipientAccountId);
      } catch (error) {
        return Promise.resolve(errorResult(error));
      }
      const { recipientAccountId, idempotencyKey } = input;
      return mutate(context, {
        action: 'friends.request.create',
        targetAccountId: recipientAccountId,
        idempotencyKey,
        payload: { recipientAccountId },
        operation(db, now, actorAccountId) {
          if (isBlocked(db, actorAccountId, recipientAccountId)) {
            throw new SocialFailure('BLOCKED');
          }
          const [accountA, accountB] = pair(actorAccountId, recipientAccountId);
          const relationship = db.prepare(`
            SELECT relationship_id FROM friend_relationships
            WHERE account_a = ? AND account_b = ? AND state = 'ACTIVE'
          `).get(accountA, accountB);
          if (relationship) {
            return { state: 'ACCEPTED', relationshipId: relationship.relationship_id, existing: true };
          }
          const pending = db.prepare(`
            SELECT request_id, requester_account_id, recipient_account_id, created_at
            FROM friend_requests
            WHERE state = 'PENDING'
              AND ((requester_account_id = ? AND recipient_account_id = ?)
                OR (requester_account_id = ? AND recipient_account_id = ?))
          `).get(actorAccountId, recipientAccountId, recipientAccountId, actorAccountId);
          if (pending) {
            return {
              state: 'PENDING', requestId: pending.request_id,
              requesterAccountId: pending.requester_account_id,
              recipientAccountId: pending.recipient_account_id,
              createdAt: pending.created_at, existing: true,
            };
          }
          const requestId = ids.next('friend-request');
          requireId(requestId);
          db.prepare(`
            INSERT INTO friend_requests
              (request_id, requester_account_id, recipient_account_id, state, created_at, updated_at)
            VALUES (?, ?, ?, 'PENDING', ?, ?)
          `).run(requestId, actorAccountId, recipientAccountId, now, now);
          return {
            state: 'PENDING', requestId, requesterAccountId: actorAccountId,
            recipientAccountId, createdAt: now, existing: false,
          };
        },
      });
    },

    respondToFriendRequest(context, input) {
      try {
        requireRecord(input, ['requestId', 'response', 'idempotencyKey']);
        requireId(input.requestId);
        if (!['ACCEPT', 'DECLINE'].includes(input.response)) {
          throw new SocialFailure('INVALID_ARGUMENT');
        }
      } catch (error) {
        return Promise.resolve(errorResult(error));
      }
      const { requestId, response: decision, idempotencyKey } = input;
      return mutate(context, {
        action: 'friends.request.respond',
        resource: { requestId },
        idempotencyKey,
        payload: { requestId, response: decision },
        operation(db, now, actorAccountId) {
          const request = db.prepare(`
            SELECT request_id, requester_account_id, recipient_account_id, state
            FROM friend_requests WHERE request_id = ?
          `).get(requestId);
          if (!request || request.recipient_account_id !== actorAccountId) {
            throw new SocialFailure('NOT_FOUND_OR_HIDDEN');
          }
          const [accountA, accountB] = pair(request.requester_account_id, request.recipient_account_id);
          if (decision === 'ACCEPT') {
            if (isBlocked(db, accountA, accountB)) throw new SocialFailure('BLOCKED');
            if (request.state === 'ACCEPTED') {
              const existing = db.prepare(`
                SELECT relationship_id FROM friend_relationships
                WHERE account_a = ? AND account_b = ? AND state = 'ACTIVE'
              `).get(accountA, accountB);
              if (existing) {
                return { state: 'ACCEPTED', requestId, relationshipId: existing.relationship_id, existing: true };
              }
            }
            if (request.state !== 'PENDING') throw new SocialFailure('INVALID_STATE');
            const existing = db.prepare(`
              SELECT relationship_id FROM friend_relationships
              WHERE account_a = ? AND account_b = ?
            `).get(accountA, accountB);
            const relationshipId = existing?.relationship_id ?? ids.next('friend-relationship');
            requireId(relationshipId);
            db.prepare(`
              INSERT INTO friend_relationships
                (relationship_id, account_a, account_b, state, established_at, updated_at)
              VALUES (?, ?, ?, 'ACTIVE', ?, ?)
              ON CONFLICT(account_a, account_b) DO UPDATE SET
                state = 'ACTIVE', established_at = excluded.established_at,
                updated_at = excluded.updated_at, removed_at = NULL, removed_by_account_id = NULL
            `).run(relationshipId, accountA, accountB, now, now);
            db.prepare(`
              UPDATE friend_requests SET state = 'ACCEPTED', updated_at = ?
              WHERE request_id = ? AND state = 'PENDING'
            `).run(now, requestId);
            return { state: 'ACCEPTED', requestId, relationshipId, existing: false };
          }

          if (request.state === 'DECLINED') {
            return { state: 'DECLINED', requestId, existing: true };
          }
          if (request.state !== 'PENDING') throw new SocialFailure('INVALID_STATE');
          db.prepare(`
            UPDATE friend_requests SET state = 'DECLINED', updated_at = ?
            WHERE request_id = ? AND state = 'PENDING'
          `).run(now, requestId);
          return { state: 'DECLINED', requestId, existing: false };
        },
      });
    },

    withdrawFriendRequest(context, input) {
      try {
        requireRecord(input, ['requestId', 'idempotencyKey']);
        requireId(input.requestId);
      } catch (error) {
        return Promise.resolve(errorResult(error));
      }
      const { requestId, idempotencyKey } = input;
      return mutate(context, {
        action: 'friends.request.withdraw',
        resource: { requestId },
        idempotencyKey,
        payload: { requestId },
        operation(db, now, actorAccountId) {
          const request = db.prepare(`
            SELECT requester_account_id, state FROM friend_requests WHERE request_id = ?
          `).get(requestId);
          if (!request || request.requester_account_id !== actorAccountId) {
            throw new SocialFailure('NOT_FOUND_OR_HIDDEN');
          }
          if (request.state === 'WITHDRAWN') return { state: 'WITHDRAWN', requestId, existing: true };
          if (request.state !== 'PENDING') throw new SocialFailure('INVALID_STATE');
          db.prepare(`
            UPDATE friend_requests SET state = 'WITHDRAWN', updated_at = ?
            WHERE request_id = ? AND state = 'PENDING'
          `).run(now, requestId);
          return { state: 'WITHDRAWN', requestId, existing: false };
        },
      });
    },

    removeFriend(context, input) {
      try {
        requireRecord(input, ['friendAccountId', 'idempotencyKey']);
        requireId(input.friendAccountId);
      } catch (error) {
        return Promise.resolve(errorResult(error));
      }
      const { friendAccountId, idempotencyKey } = input;
      return mutate(context, {
        action: 'friends.relationship.remove',
        targetAccountId: friendAccountId,
        idempotencyKey,
        payload: { friendAccountId },
        operation(db, now, actorAccountId) {
          const [accountA, accountB] = pair(actorAccountId, friendAccountId);
          const relationship = db.prepare(`
            SELECT relationship_id, state FROM friend_relationships
            WHERE account_a = ? AND account_b = ?
          `).get(accountA, accountB);
          if (!relationship || relationship.state === 'REMOVED') {
            return {
              state: 'REMOVED', relationshipId: relationship?.relationship_id ?? null,
              existing: true,
            };
          }
          db.prepare(`
            UPDATE friend_relationships SET
              state = 'REMOVED', updated_at = ?, removed_at = ?, removed_by_account_id = ?
            WHERE relationship_id = ? AND state = 'ACTIVE'
          `).run(now, now, actorAccountId, relationship.relationship_id);
          return { state: 'REMOVED', relationshipId: relationship.relationship_id, existing: false };
        },
      });
    },

    blockAccount(context, input) {
      try {
        requireRecord(input, ['accountId', 'idempotencyKey']);
        requireId(input.accountId);
      } catch (error) {
        return Promise.resolve(errorResult(error));
      }
      const { accountId, idempotencyKey } = input;
      return mutate(context, {
        action: 'friends.block.create',
        targetAccountId: accountId,
        idempotencyKey,
        payload: { accountId },
        operation(db, now, actorAccountId) {
          const inserted = db.prepare(`
            INSERT OR IGNORE INTO account_blocks (blocker_account_id, blocked_account_id, created_at)
            VALUES (?, ?, ?)
          `).run(actorAccountId, accountId, now).changes > 0;
          const [accountA, accountB] = pair(actorAccountId, accountId);
          db.prepare(`
            UPDATE friend_relationships SET
              state = 'REMOVED', updated_at = ?, removed_at = ?, removed_by_account_id = ?
            WHERE account_a = ? AND account_b = ? AND state = 'ACTIVE'
          `).run(now, now, actorAccountId, accountA, accountB);
          db.prepare(`
            UPDATE friend_requests SET state = 'BLOCKED', updated_at = ?
            WHERE state = 'PENDING'
              AND ((requester_account_id = ? AND recipient_account_id = ?)
                OR (requester_account_id = ? AND recipient_account_id = ?))
          `).run(now, actorAccountId, accountId, accountId, actorAccountId);
          db.prepare(`UPDATE guild_invitations SET state = 'CANCELLED' WHERE state = 'PENDING'
            AND ((inviter_account_id = ? AND invitee_account_id = ?)
              OR (inviter_account_id = ? AND invitee_account_id = ?))`)
            .run(actorAccountId, accountId, accountId, actorAccountId);
          db.prepare(`UPDATE guild_transfers SET state = 'CANCELLED' WHERE state = 'PENDING'
            AND ((owner_account_id = ? AND recipient_account_id = ?)
              OR (owner_account_id = ? AND recipient_account_id = ?))`)
            .run(actorAccountId, accountId, accountId, actorAccountId);
          return { state: 'BLOCKED', accountId, existing: !inserted };
        },
      });
    },

    unblockAccount(context, input) {
      try {
        requireRecord(input, ['accountId', 'idempotencyKey']);
        requireId(input.accountId);
      } catch (error) {
        return Promise.resolve(errorResult(error));
      }
      const { accountId, idempotencyKey } = input;
      return mutate(context, {
        action: 'friends.block.remove',
        targetAccountId: accountId,
        idempotencyKey,
        payload: { accountId },
        operation(db, _now, actorAccountId) {
          const removed = db.prepare(`
            DELETE FROM account_blocks
            WHERE blocker_account_id = ? AND blocked_account_id = ?
          `).run(actorAccountId, accountId).changes > 0;
          return { state: 'UNBLOCKED', accountId, existing: !removed };
        },
      });
    },

    listFriends(context) {
      return read(context, 'friends.relationship.list', (db, actorAccountId) => ({
        friends: db.prepare(`
          SELECT relationship_id AS relationshipId,
            CASE WHEN account_a = ? THEN account_b ELSE account_a END AS accountId,
            established_at AS establishedAt
          FROM friend_relationships r
          WHERE (account_a = ? OR account_b = ?) AND state = 'ACTIVE'
            AND NOT EXISTS (
              SELECT 1 FROM account_blocks b
              WHERE (b.blocker_account_id = ? AND b.blocked_account_id =
                CASE WHEN r.account_a = ? THEN r.account_b ELSE r.account_a END)
                 OR (b.blocked_account_id = ? AND b.blocker_account_id =
                CASE WHEN r.account_a = ? THEN r.account_b ELSE r.account_a END)
            )
          ORDER BY established_at, relationship_id
        `).all(actorAccountId, actorAccountId, actorAccountId,
          actorAccountId, actorAccountId, actorAccountId, actorAccountId),
      }));
    },

    listFriendRequests(context, input) {
      try {
        requireRecord(input, ['direction']);
        if (!['INCOMING', 'OUTGOING'].includes(input.direction)) {
          throw new SocialFailure('INVALID_ARGUMENT');
        }
      } catch (error) {
        return Promise.resolve(errorResult(error));
      }
      const { direction } = input;
      return read(context, 'friends.request.list', (db, actorAccountId) => {
        const ownerColumn = direction === 'INCOMING' ? 'recipient_account_id' : 'requester_account_id';
        const otherColumn = direction === 'INCOMING' ? 'requester_account_id' : 'recipient_account_id';
        return {
          requests: db.prepare(`
            SELECT request_id AS requestId, ${otherColumn} AS accountId,
              created_at AS createdAt
            FROM friend_requests r
            WHERE ${ownerColumn} = ? AND state = 'PENDING'
              AND NOT EXISTS (
                SELECT 1 FROM account_blocks b
                WHERE (b.blocker_account_id = r.requester_account_id
                    AND b.blocked_account_id = r.recipient_account_id)
                   OR (b.blocker_account_id = r.recipient_account_id
                    AND b.blocked_account_id = r.requester_account_id)
              )
            ORDER BY created_at, request_id
          `).all(actorAccountId),
        };
      });
    },
  });
}
