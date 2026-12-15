# Local mission authority integration

The local mission provider remains unavailable by default. An embedding host
may inject independently trusted `readinessAuthority` and
`missionEvidenceAuthority` into `createLocalMissionProvider`; no such
production authority is configured here. Merely configuring catalog endpoints
or setting a mission's `available` field does not enable it.

`readinessAuthority.withReadiness(binding, callback)` must synchronously hold
the authoritative readiness/revocation lock until the callback returns, and
return its result. Its assertion has exactly `schema_version:1`, `binding`,
`issued_at_ms`, `expires_at_ms`, `lease_id`, and `proof`; it must match the
requested binding, be current for no more than 30 seconds, and pass the
synchronous `verifyReadiness({binding, assertion})` check. The trusted
authority must verify the proof and ongoing readiness, not simply echo input.
The binding covers catalog identity/version and full catalog/layout/quest digests,
mission and goal version, objective and event, map/package, and both authored
extraction endpoint identities and tuning. Missing, stale, malformed, mismatched, rejected or
asynchronous assertions fail closed. Runtime safety still depends on the
host implementing the lock and authenticated proof correctly.

`missionEvidenceAuthority.verifyEvidence({binding, event})` must synchronously
verify the exact committed extraction and participant/admission/map binding
against an independent durable authority, including extraction endpoint proof.
The current local outbox alone is not that proof. Unverified or stale
eligibility stays pending; no progress is granted. Readiness is checked again
for acceptance and evidence application. Existing progress is preserved when
readiness is lost. No shot, client claim, or combat ledger death is extraction
evidence.

For reward integration, the host may also inject a separate
`rewardReceiptAuthority` with synchronous `getReceipt(receiptRef)` and
`verifyReceipt(receipt)` methods backed by the reward owner's durable ledger.
The host-only `provider.rewardProgression` exposes the progression service's
`getPendingEntitlementIntents(credential)` and
`applyEntitlementReceipt(credential, request)` for the authenticated reward
worker. The host must authenticate that worker and map its subject/scope to the
correct scoped local server credential. Player credentials are denied. A receipt
must exactly equal the owner's durable record, pass independent verification,
and bind the goal and pending entitlement; rejected receipts leave the
entitlement pending. The worker must retry the same durable intent after failure.
No reward catalog, reward worker, credentials, production persistence, or
authored reward references are configured by this package.

These are trusted in-process ports, not a network security protocol. Native
raid authority, runtime readiness, reward fulfillment, and multiplayer
integration remain unverified; this is not beta readiness.
