# Unreal Engine dedicated-server / multiclient acceptance harness

This harness is **BLOCKED/INCOMPLETE by design** for runtime multiplayer
acceptance. It does not invent a dedicated-server target, executable, map,
readiness signal, client action, rejection result, disconnect result, or
multiplayer pass. It does not start processes and does not accept regex/log-text
markers as evidence.

## Current verdict

`BLOCKED/INCOMPLETE`.

- The main checkout has no verified dedicated-server executable or acceptance
  map for this harness.
- The inspected gameplay copy at
  `<session-state>/files/ue-dev` is an isolated draft. It is not necessarily the
  exact project/build under test in the main checkout.
- The main checkout Git revision is recorded only as main-checkout metadata.
  It is not claimed to identify or prove the isolated UE draft.
- No independent scenario driver or independent evidence verifier exists.
  Consequently log-marker matching can never produce a PASS.

## Commands

From `tests/ue-acceptance`:

```powershell
npm test
npm run preflight
node ./run.js --manifest ./acceptance.example.json --preflight
node ./run.js --manifest <real-acceptance-manifest.json>
```

The manifest must name existing files and existing client/server processes,
and must eventually provide independent scenario-driving evidence. Legacy
`observables` and `readyRegex` fields are rejected. The harness exits:

- `0`: `--preflight` completed as `PRECHECK_ONLY` (not an acceptance pass)
- `2`: reserved for future verifier/runtime evidence failure
- `3`: invalid manifest, missing prerequisite, or BLOCKED/INCOMPLETE

Preflight evidence is written under `tests/ue-acceptance/artifacts/<run>/`.
No runtime acceptance run or PASS is emitted. Arbitrary matching text,
including text that claims joins, authority, rejection, or disconnect, is
insufficient.

## Required manifest fields

- `project`: existing `.uproject`
- `serverTarget`: existing server build target source
- `serverExecutable`: existing server executable
- `serverArgs`: arguments, including an explicit real map only if the executable
  contract requires it
- `mapFile`: existing `.umap` file
- `clients`: at least two existing client executables and argument arrays
- `timeoutSeconds`: positive deadline for future process/verifier use
- no legacy `observables` or `readyRegex` fields
- no acceptance PASS until an independent scenario driver, topology, process
  identity, authoritative server read-back, client-action trace, and revision
  evidence contract is implemented and reviewed

The harness does not add to or replace UE automation tests. A real UE run must
still provide revision, engine/toolchain, topology, hardware, build mode,
scenario, and sanitized logs in the evidence package.
