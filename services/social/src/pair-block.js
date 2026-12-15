export function isPairBlocked(db, accountA, accountB) {
  return Boolean(db.prepare(`
    SELECT 1 FROM account_blocks
    WHERE (blocker_account_id = ? AND blocked_account_id = ?)
       OR (blocker_account_id = ? AND blocked_account_id = ?)
  `).get(accountA, accountB, accountB, accountA));
}
