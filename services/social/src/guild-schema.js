export const GUILD_SCHEMA = `
  CREATE TABLE guilds (
    guild_id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    owner_account_id TEXT NOT NULL,
    state TEXT NOT NULL CHECK(state IN ('ACTIVE', 'DISBANDED')),
    created_at INTEGER NOT NULL CHECK(created_at >= 0)
  ) STRICT;
  CREATE TABLE guild_members (
    guild_id TEXT NOT NULL REFERENCES guilds(guild_id),
    account_id TEXT NOT NULL,
    joined_at INTEGER NOT NULL CHECK(joined_at >= 0),
    PRIMARY KEY(guild_id, account_id)
  ) STRICT;
  CREATE TABLE guild_invitations (
    invitation_id TEXT PRIMARY KEY,
    guild_id TEXT NOT NULL REFERENCES guilds(guild_id),
    inviter_account_id TEXT NOT NULL,
    invitee_account_id TEXT NOT NULL,
    state TEXT NOT NULL CHECK(state IN ('PENDING','ACCEPTED','DECLINED','CANCELLED')),
    created_at INTEGER NOT NULL CHECK(created_at >= 0)
  ) STRICT;
  CREATE UNIQUE INDEX guild_one_pending_invitation
    ON guild_invitations(guild_id, invitee_account_id) WHERE state = 'PENDING';
  CREATE TABLE guild_transfers (
    transfer_id TEXT PRIMARY KEY,
    guild_id TEXT NOT NULL REFERENCES guilds(guild_id),
    owner_account_id TEXT NOT NULL,
    recipient_account_id TEXT NOT NULL,
    state TEXT NOT NULL CHECK(state IN ('PENDING','ACCEPTED','DECLINED','CANCELLED')),
    created_at INTEGER NOT NULL CHECK(created_at >= 0)
  ) STRICT;
  CREATE UNIQUE INDEX guild_one_pending_transfer
    ON guild_transfers(guild_id) WHERE state = 'PENDING';
`;

export const GUILD_OBJECTS = [
  'guilds', 'guild_members', 'guild_invitations', 'guild_transfers',
  'guild_one_pending_invitation', 'guild_one_pending_transfer',
];
