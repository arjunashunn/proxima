export function createGuildMethods({ mutate, read, requireRecord, requireId, errorResult,
  SocialFailure, isBlocked, ids }) {
  const fail = (code) => { throw new SocialFailure(code); };
  const checked = (input, fields, fn) => {
    try {
      requireRecord(input, fields);
      return fn();
    } catch (error) {
      return Promise.resolve(errorResult(error));
    }
  };
  const guildById = (db, id) => db.prepare(
    "SELECT guild_id, name, owner_account_id FROM guilds WHERE guild_id = ? AND state = 'ACTIVE'",
  ).get(id);
  const ownerGuild = (db, id, actor) => {
    const guild = guildById(db, id);
    if (!guild || guild.owner_account_id !== actor) fail('NOT_FOUND_OR_HIDDEN');
    return guild;
  };
  const isMember = (db, guild, account) => guild.owner_account_id === account || Boolean(
    db.prepare('SELECT 1 FROM guild_members WHERE guild_id = ? AND account_id = ?')
      .get(guild.guild_id, account),
  );
  const memberGuild = (db, id, actor) => {
    const guild = guildById(db, id);
    if (!guild || !isMember(db, guild, actor)
      || (guild.owner_account_id !== actor && isBlocked(db, actor, guild.owner_account_id))) {
      fail('NOT_FOUND_OR_HIDDEN');
    }
    return guild;
  };
  const newId = (kind) => {
    const id = ids.next(kind);
    requireId(id);
    return id;
  };
  const cancelTarget = (db, guildId, accountId) => {
    db.prepare(`UPDATE guild_invitations SET state = 'CANCELLED'
      WHERE guild_id = ? AND invitee_account_id = ? AND state = 'PENDING'`).run(guildId, accountId);
    db.prepare(`UPDATE guild_transfers SET state = 'CANCELLED'
      WHERE guild_id = ? AND recipient_account_id = ? AND state = 'PENDING'`).run(guildId, accountId);
  };

  return {
    createGuild(context, input) {
      return checked(input, ['name', 'idempotencyKey'], () => {
        const { name, idempotencyKey } = input;
        if (typeof name !== 'string' || name.trim() !== name || name.length < 1 || name.length > 80
          || /[\u0000-\u001f\u007f]/.test(name)) fail('INVALID_ARGUMENT');
        return mutate(context, {
          action: 'guild.create', idempotencyKey, payload: { name },
          operation(db, now, actor) {
            const guildId = newId('guild');
            db.prepare(`INSERT INTO guilds (guild_id, name, owner_account_id, state, created_at)
              VALUES (?, ?, ?, 'ACTIVE', ?)`).run(guildId, name, actor, now);
            return { guildId, name, role: 'OWNER', state: 'ACTIVE' };
          },
        });
      });
    },
    inviteGuildMember(context, input) {
      return checked(input, ['guildId', 'accountId', 'idempotencyKey'], () => {
        const { guildId, accountId, idempotencyKey } = input;
        requireId(guildId);
        requireId(accountId);
        return mutate(context, {
          action: 'guild.invite', targetAccountId: accountId, resource: { guildId },
          idempotencyKey, payload: { guildId, accountId },
          operation(db, now, actor) {
            const guild = ownerGuild(db, guildId, actor);
            if (isBlocked(db, actor, accountId)) fail('NOT_FOUND_OR_HIDDEN');
            if (isMember(db, guild, accountId)) fail('INVALID_STATE');
            const existing = db.prepare(`SELECT invitation_id FROM guild_invitations
              WHERE guild_id = ? AND invitee_account_id = ? AND state = 'PENDING'`).get(guildId, accountId);
            if (existing) return { invitationId: existing.invitation_id, state: 'PENDING', existing: true };
            const invitationId = newId('guild-invitation');
            db.prepare(`INSERT INTO guild_invitations
              (invitation_id, guild_id, inviter_account_id, invitee_account_id, state, created_at)
              VALUES (?, ?, ?, ?, 'PENDING', ?)`).run(invitationId, guildId, actor, accountId, now);
            return { invitationId, state: 'PENDING', existing: false };
          },
        });
      });
    },
    respondToGuildInvitation(context, input) {
      return checked(input, ['invitationId', 'response', 'idempotencyKey'], () => {
        const { invitationId, response, idempotencyKey } = input;
        requireId(invitationId);
        if (!['ACCEPT', 'DECLINE'].includes(response)) fail('INVALID_ARGUMENT');
        return mutate(context, {
          action: 'guild.invitation.respond', resource: { invitationId },
          idempotencyKey, payload: { invitationId, response },
          operation(db, now, actor) {
            const invite = db.prepare('SELECT * FROM guild_invitations WHERE invitation_id = ?').get(invitationId);
            if (!invite || invite.invitee_account_id !== actor) fail('NOT_FOUND_OR_HIDDEN');
            if (invite.state !== 'PENDING') fail('INVALID_STATE');
            const guild = guildById(db, invite.guild_id);
            if (!guild || guild.owner_account_id !== invite.inviter_account_id
              || isBlocked(db, actor, guild.owner_account_id)) fail('NOT_FOUND_OR_HIDDEN');
            if (response === 'ACCEPT') {
              if (isMember(db, guild, actor)) fail('INVALID_STATE');
              db.prepare('INSERT INTO guild_members (guild_id, account_id, joined_at) VALUES (?, ?, ?)')
                .run(guild.guild_id, actor, now);
            }
            const state = response === 'ACCEPT' ? 'ACCEPTED' : 'DECLINED';
            db.prepare('UPDATE guild_invitations SET state = ? WHERE invitation_id = ?').run(state, invitationId);
            return { invitationId, guildId: guild.guild_id, state };
          },
        });
      });
    },
    leaveGuild(context, input) {
      return checked(input, ['guildId', 'idempotencyKey'], () => {
        const { guildId, idempotencyKey } = input;
        requireId(guildId);
        return mutate(context, {
          action: 'guild.leave', resource: { guildId }, idempotencyKey, payload: { guildId },
          operation(db, _now, actor) {
            const guild = guildById(db, guildId);
            if (!guild) fail('NOT_FOUND_OR_HIDDEN');
            if (guild.owner_account_id === actor) fail('OWNER_MUST_TRANSFER_OR_DISBAND');
            const removed = db.prepare('DELETE FROM guild_members WHERE guild_id = ? AND account_id = ?')
              .run(guildId, actor).changes;
            if (!removed) fail('NOT_FOUND_OR_HIDDEN');
            cancelTarget(db, guildId, actor);
            return { guildId, state: 'LEFT' };
          },
        });
      });
    },
    removeGuildMember(context, input) {
      return checked(input, ['guildId', 'accountId', 'idempotencyKey'], () => {
        const { guildId, accountId, idempotencyKey } = input;
        requireId(guildId);
        requireId(accountId);
        return mutate(context, {
          action: 'guild.member.remove', targetAccountId: accountId, resource: { guildId },
          idempotencyKey, payload: { guildId, accountId },
          operation(db, _now, actor) {
            ownerGuild(db, guildId, actor);
            const removed = db.prepare('DELETE FROM guild_members WHERE guild_id = ? AND account_id = ?')
              .run(guildId, accountId).changes;
            if (!removed) fail('NOT_FOUND_OR_HIDDEN');
            cancelTarget(db, guildId, accountId);
            return { guildId, accountId, state: 'REMOVED' };
          },
        });
      });
    },
    proposeGuildTransfer(context, input) {
      return checked(input, ['guildId', 'accountId', 'idempotencyKey'], () => {
        const { guildId, accountId, idempotencyKey } = input;
        requireId(guildId);
        requireId(accountId);
        return mutate(context, {
          action: 'guild.owner.propose', targetAccountId: accountId, resource: { guildId },
          idempotencyKey, payload: { guildId, accountId },
          operation(db, now, actor) {
            const guild = ownerGuild(db, guildId, actor);
            if (!isMember(db, guild, accountId) || isBlocked(db, actor, accountId)) fail('NOT_FOUND_OR_HIDDEN');
            const pending = db.prepare(`SELECT transfer_id, recipient_account_id FROM guild_transfers
              WHERE guild_id = ? AND state = 'PENDING'`).get(guildId);
            if (pending) {
              if (pending.recipient_account_id !== accountId) fail('CONFLICT');
              return { transferId: pending.transfer_id, state: 'PENDING', existing: true };
            }
            const transferId = newId('guild-transfer');
            db.prepare(`INSERT INTO guild_transfers
              (transfer_id, guild_id, owner_account_id, recipient_account_id, state, created_at)
              VALUES (?, ?, ?, ?, 'PENDING', ?)`).run(transferId, guildId, actor, accountId, now);
            return { transferId, state: 'PENDING', existing: false };
          },
        });
      });
    },
    respondToGuildTransfer(context, input) {
      return checked(input, ['transferId', 'response', 'idempotencyKey'], () => {
        const { transferId, response, idempotencyKey } = input;
        requireId(transferId);
        if (!['ACCEPT', 'DECLINE'].includes(response)) fail('INVALID_ARGUMENT');
        return mutate(context, {
          action: 'guild.owner.respond', resource: { transferId },
          idempotencyKey, payload: { transferId, response },
          operation(db, now, actor) {
            const transfer = db.prepare('SELECT * FROM guild_transfers WHERE transfer_id = ?').get(transferId);
            if (!transfer || transfer.recipient_account_id !== actor) fail('NOT_FOUND_OR_HIDDEN');
            if (transfer.state !== 'PENDING') fail('INVALID_STATE');
            const guild = guildById(db, transfer.guild_id);
            if (!guild || guild.owner_account_id !== transfer.owner_account_id
              || !isMember(db, guild, actor) || isBlocked(db, actor, guild.owner_account_id)) {
              fail('NOT_FOUND_OR_HIDDEN');
            }
            if (response === 'ACCEPT') {
              db.prepare('DELETE FROM guild_members WHERE guild_id = ? AND account_id = ?').run(guild.guild_id, actor);
              db.prepare('INSERT INTO guild_members (guild_id, account_id, joined_at) VALUES (?, ?, ?)')
                .run(guild.guild_id, guild.owner_account_id, now);
              db.prepare('UPDATE guilds SET owner_account_id = ? WHERE guild_id = ?').run(actor, guild.guild_id);
              db.prepare(`UPDATE guild_invitations SET state = 'CANCELLED'
                WHERE guild_id = ? AND state = 'PENDING'`).run(guild.guild_id);
            }
            const state = response === 'ACCEPT' ? 'ACCEPTED' : 'DECLINED';
            db.prepare('UPDATE guild_transfers SET state = ? WHERE transfer_id = ?').run(state, transferId);
            return { transferId, guildId: guild.guild_id, state };
          },
        });
      });
    },
    disbandGuild(context, input) {
      return checked(input, ['guildId', 'idempotencyKey'], () => {
        const { guildId, idempotencyKey } = input;
        requireId(guildId);
        return mutate(context, {
          action: 'guild.disband', resource: { guildId }, idempotencyKey, payload: { guildId },
          operation(db, _now, actor) {
            ownerGuild(db, guildId, actor);
            db.prepare("UPDATE guilds SET state = 'DISBANDED' WHERE guild_id = ?").run(guildId);
            db.prepare('DELETE FROM guild_members WHERE guild_id = ?').run(guildId);
            db.prepare("UPDATE guild_invitations SET state = 'CANCELLED' WHERE guild_id = ? AND state = 'PENDING'").run(guildId);
            db.prepare("UPDATE guild_transfers SET state = 'CANCELLED' WHERE guild_id = ? AND state = 'PENDING'").run(guildId);
            return { guildId, state: 'DISBANDED' };
          },
        });
      });
    },
    cancelGuildInvitation(context, input) {
      return checked(input, ['invitationId', 'idempotencyKey'], () => {
        const { invitationId, idempotencyKey } = input;
        requireId(invitationId);
        return mutate(context, {
          action: 'guild.invitation.cancel', resource: { invitationId },
          idempotencyKey, payload: { invitationId },
          operation(db, _now, actor) {
            const invite = db.prepare('SELECT * FROM guild_invitations WHERE invitation_id = ?').get(invitationId);
            if (!invite) fail('NOT_FOUND_OR_HIDDEN');
            ownerGuild(db, invite.guild_id, actor);
            if (invite.state !== 'PENDING') fail('INVALID_STATE');
            db.prepare("UPDATE guild_invitations SET state = 'CANCELLED' WHERE invitation_id = ?").run(invitationId);
            return { invitationId, state: 'CANCELLED' };
          },
        });
      });
    },
    cancelGuildTransfer(context, input) {
      return checked(input, ['transferId', 'idempotencyKey'], () => {
        const { transferId, idempotencyKey } = input;
        requireId(transferId);
        return mutate(context, {
          action: 'guild.owner.cancel', resource: { transferId },
          idempotencyKey, payload: { transferId },
          operation(db, _now, actor) {
            const transfer = db.prepare('SELECT * FROM guild_transfers WHERE transfer_id = ?').get(transferId);
            if (!transfer) fail('NOT_FOUND_OR_HIDDEN');
            ownerGuild(db, transfer.guild_id, actor);
            if (transfer.state !== 'PENDING') fail('INVALID_STATE');
            db.prepare("UPDATE guild_transfers SET state = 'CANCELLED' WHERE transfer_id = ?").run(transferId);
            return { transferId, state: 'CANCELLED' };
          },
        });
      });
    },
    listGuilds(context) {
      return read(context, 'guild.list', (db, actor) => ({
        guilds: db.prepare(`SELECT g.guild_id AS guildId, g.name,
          CASE WHEN g.owner_account_id = ? THEN 'OWNER' ELSE 'MEMBER' END AS role
          FROM guilds g WHERE g.state = 'ACTIVE'
          AND (g.owner_account_id = ? OR EXISTS
            (SELECT 1 FROM guild_members m WHERE m.guild_id = g.guild_id AND m.account_id = ?))
          AND NOT EXISTS (SELECT 1 FROM account_blocks b WHERE
            (b.blocker_account_id = ? AND b.blocked_account_id = g.owner_account_id)
            OR (b.blocker_account_id = g.owner_account_id AND b.blocked_account_id = ?))
          ORDER BY g.guild_id`).all(actor, actor, actor, actor, actor).map((row) => ({ ...row })),
      }));
    },
    listGuildInvitations(context) {
      return read(context, 'guild.invitation.list', (db, actor) => ({
        invitations: db.prepare(`SELECT i.invitation_id AS invitationId, i.guild_id AS guildId, g.name
          FROM guild_invitations i JOIN guilds g ON g.guild_id = i.guild_id
          WHERE i.invitee_account_id = ? AND i.state = 'PENDING' AND g.state = 'ACTIVE'
          AND i.inviter_account_id = g.owner_account_id
          AND NOT EXISTS (SELECT 1 FROM account_blocks b WHERE
            (b.blocker_account_id = ? AND b.blocked_account_id = g.owner_account_id)
            OR (b.blocker_account_id = g.owner_account_id AND b.blocked_account_id = ?))
          ORDER BY i.invitation_id`).all(actor, actor, actor).map((row) => ({ ...row })),
      }));
    },
    listGuildTransfers(context) {
      return read(context, 'guild.owner.list', (db, actor) => ({
        transfers: db.prepare(`SELECT t.transfer_id AS transferId, t.guild_id AS guildId, g.name
          FROM guild_transfers t JOIN guilds g ON g.guild_id = t.guild_id
          JOIN guild_members m ON m.guild_id = t.guild_id AND m.account_id = t.recipient_account_id
          WHERE t.recipient_account_id = ? AND t.state = 'PENDING' AND g.state = 'ACTIVE'
          AND t.owner_account_id = g.owner_account_id
          AND NOT EXISTS (SELECT 1 FROM account_blocks b WHERE
            (b.blocker_account_id = ? AND b.blocked_account_id = g.owner_account_id)
            OR (b.blocker_account_id = g.owner_account_id AND b.blocked_account_id = ?))
          ORDER BY t.transfer_id`).all(actor, actor, actor).map((row) => ({ ...row })),
      }));
    },
    listGuildMembers(context, input) {
      return checked(input, ['guildId'], () => {
        const { guildId } = input;
        requireId(guildId);
        return read(context, 'guild.member.list', (db, actor) => {
          const guild = memberGuild(db, guildId, actor);
          const candidates = [
            { accountId: guild.owner_account_id, role: 'OWNER' },
            ...db.prepare('SELECT account_id AS accountId FROM guild_members WHERE guild_id = ? ORDER BY account_id')
              .all(guildId).map((row) => ({ accountId: row.accountId, role: 'MEMBER' })),
          ];
          return { guildId, name: guild.name,
            members: candidates.filter((member) => member.accountId === actor || !isBlocked(db, actor, member.accountId)) };
        }, { guildId });
      });
    },
  };
}
