# Initial Acceptance Plan

**Status:** Qualification plan only; no build, test, security review, performance
run, or acceptance result is asserted here.  
**Scope:** The first executable raid milestone and the eventual beta.  
**Authority:** The swarm master prompt, feature/code-generation protocols, beta
criteria, and `docs/architecture/SWARM_BASELINE.md`.

## 1. Purpose and acceptance rules

Use this plan to qualify each increment with reproducible evidence, not to
declare the current repository ready. The baseline describes an earlier
planning-stage snapshot and is not a current inventory. The gates below have
not been passed; see the current qualification status at the end of this plan.

An increment is accepted only when its required checks have evidence tied to
the exact source revision, engine/toolchain, build configuration, test data,
and commands used. A missing run, missing evidence, unsupported toolchain, or
unresolved blocker is **NOT RUN / BLOCKED**, never PASS. A failure is not
reclassified as a pass because other checks succeeded. Report skipped checks
and their reason explicitly.

The feature protocol applies at every stage: a feature remains In Progress
until unit, integration, multiplayer, performance, static analysis, security,
documentation, telemetry, metrics, profiling, exploit review, load, and
regression evidence are present. Where a category genuinely does not apply to
the scoped feature, record the rationale and obtain QA/integration-owner
approval; do not silently omit it.

### Gate language

- **Measurable now** means the result has an unambiguous observable criterion
  (for example, test command exit code is zero, a required artifact exists, or
  a stated beta count is met). It does not imply the repository has run it.
- **Numeric target required** means a relevant quantity or budget has not been
  approved. Record the measurement, but do not claim a budget pass until the
  product/architecture owner sets the threshold and environment.
- **Toolchain/setup required** means acceptance is blocked until the named
  environment, target, or automation is established and validated.

Do not silently turn proposed thresholds into product requirements. Record
target, unit, measurement method, test conditions, owner, and approval before
using a numeric budget as a release gate.

## 2. Staged qualification

| Stage | Scope and exit decision | Measurable exit evidence | Unresolved decisions / blockers |
|---|---|---|---|
| **Q0 — Qualification readiness** | Establish an approved architecture and reproducible test/build environment before implementation acceptance. | Five dependency matrices and subsystem ownership are reviewed; first-raid scope and contracts are approved; a clean checkout can build the intended target using documented steps; automated test command and evidence retention are identified. | A local incremental baseline editor build succeeded using an engine change now included in the pinned submodule commit and a shortened drive path. Clean-checkout reproducibility, intended game/server targets, target hardware, and numeric network/performance budgets remain unverified. |
| **Q1 — First executable raid** | Qualify a small, runnable client/server raid slice, not a beta. Scope its critical journeys from approved contracts (such as connecting to a raid, executing the approved core loop, and completing/exiting with a verified result). | Clean build and startup; approved journeys pass their automated checks; server authority is demonstrated for scoped state changes; multiplayer tests pass on the agreed topology; static/security/exploit checks have no blocking findings; telemetry and profiling evidence is captured; docs and regression tests are present. Evidence is revision- and environment-specific. | Product owners must define the exact raid loop, supported player count/topology, game-state authority rules, target hardware, acceptable latency/bandwidth/frame-time/server-load budgets, load profile, and any service dependencies. No Q1 pass until required numeric budgets and toolchain are approved. |
| **Q2 — Integrated progression systems** | Qualify each introduced persistence, progression, economy, AI, social, or content system against its contract and integration dependencies. | Per-feature test layers and feature-protocol evidence pass; persistence and transactional boundaries are exercised; cross-system journeys and upgrade/migration regression evidence pass; operational and telemetry signals are reviewed. | Numeric scale, availability, recovery, retention, privacy, and service SLAs remain owner decisions unless already approved. Beta-only systems are not implied by Q1. |
| **Q3 — Beta qualification** | Qualify the complete beta scope from `014_BETA_READY_CRITERIA.md`. | Every listed beta criterion has current evidence and an accountable owner; exact content counts and 100-hour progression path are demonstrated; no placeholders, missing UI/systems, mock-data dependencies, or unresolved blockers remain; all applicable quality gates pass. | Beta hardware matrix, performance/load budgets, player scale, regions, availability/recovery targets, accessibility/localization acceptance measures, release support model, and deployment/toolchain setup require approval where not specified. Beta is not declared until all criteria and blockers are resolved. |

### Q1 scope control

Before Q1 testing, publish a versioned acceptance scope listing the actual
client/server targets, raid lifecycle, player roles, critical journeys,
networked state, map/content used, dependencies, and exclusions. Derive tests
from the approved interface and feature contracts; this plan does not assume
which weapons, AI, extraction rules, maps, services, or content are implemented.
Any change to that scope requires an impact review of tests, telemetry,
security, performance, and regression coverage.

## 3. Verification layers and evidence gates

These are required evidence categories, not claims that infrastructure or
features currently exist. Each test tier uses the agreed canonical build/test
entry point, reports exact commands and exit codes, and retains machine-readable
results plus relevant logs. Do not mask failures with retries or omit flaky
tests; report retries, quarantines, and environment failures separately.

| Layer | Q1 first-raid acceptance | Q2/Q3 extension |
|---|---|---|
| **Build, startup, and smoke** | Build the approved client and dedicated/server target from a clean checkout using the documented UE 5.8 toolchain. Start each required process and verify readiness using an agreed health/readiness signal. Preserve build logs, artifact identity, startup logs, and exit codes. A missing target or reproducibility failure blocks acceptance. | Repeat across the approved build/configuration matrix; verify packaged artifacts and deployment/start/stop health checks. |
| **Unit** | Exercise deterministic rules and state transitions within each owned subsystem, including boundary and invalid-input cases. Require all tests in the scoped suite to pass; retain report and command exit code. | Expand to all beta-critical rules, content-data validation, and migration/compatibility logic. |
| **Integration** | Run real module/service boundaries where available: gameplay framework, replication, raid lifecycle, and any approved persistence/backend dependency. Verify contract behavior and state read-back, failure handling, and cleanup. Isolated mocks may support unit tests but do not replace required boundary tests. | Test cross-system flows, persistence durability, transaction/idempotency behavior, service failure/recovery, and schema/content compatibility. |
| **Multiplayer / network** | On the approved client/server topology, exercise a real multi-client interaction; set client count and topology in the approved Q1 scope. Verify join/leave, authoritative state change, replication consistency, invalid/unauthorized client requests, and disconnect/reconnect behavior where supported. Compare client-visible outcomes with server-authoritative results; preserve server/client logs and packet/replication diagnostics. | Test the approved maximum party/raid size, concurrency/load profile, matchmaking and dedicated-server allocation, reconnect/recovery, and regional/network conditions. |
| **Performance / scalability** | Capture baseline measurements for the agreed representative raid scenario, hardware, player count, build mode, duration, and instrumentation. Measure client frame time, server frame/tick time, CPU, memory, network bandwidth/traffic, and relevant replication/AI costs. A report without approved budgets is diagnostic evidence only, not a performance pass. | Repeat at approved peak and soak loads; compare to owner-approved thresholds and prior baselines; document regressions, variance, and headroom. |
| **Static analysis / build diagnostics** | Run the approved compiler/static-analysis, formatting, and content/config validators. Record tool versions, ruleset, findings, suppressions, and baseline. No new unreviewed blocking diagnostics; every suppression has owner and justification. | Apply consistently to all modules, targets, dependencies, and content pipelines; verify suppressions and dependency findings remain current. |
| **Security review** | Review the threat model and trust boundaries for the scoped raid. Confirm server authorization/validation for client-originated actions and safe handling of identity/configuration/secrets. Record findings with severity, exploitability, owner, fix/retest evidence, or explicit accepted-risk approval. | Cover all beta systems and service boundaries, including identity, persistence, economy/marketplace, matchmaking, social/voice, administration, and deployment configuration as those systems enter scope. |
| **Exploit / abuse review** | Conduct adversarial scenario review and controlled tests for scoped gameplay authority, replication, movement/combat/interaction inputs, duplication/replay, and raid result/reward paths if present. Demonstrate that clients cannot authoritatively grant outcomes reserved to the server. Evidence includes test cases, observed server outcomes, findings, and retests. | Extend to economy fraud, marketplace settlement, progression, social abuse, matchmaking, moderation, persistence, and operational/admin abuse paths. No known exploitable critical path remains open at release. |
| **Telemetry / metrics** | Define event names, schema/version, ownership, sampling/privacy boundaries, and expected emission for startup, connection/raid lifecycle, key scoped outcomes, errors, and performance signals. Verify representative events arrive, correlate to a test run without exposing secrets, and can be queried/diagnosed. A schema document alone is not runtime evidence. | Verify dashboards/alerts, retention/access controls, crash reporting, operational health, and product metrics for all beta systems. Quantitative alert thresholds and service objectives need approved targets. |
| **Profiling** | Capture repeatable Unreal Insights (or approved equivalent) traces for representative client and server raid sessions. Include build/configuration, hardware, scenario, duration, and trace location; identify relevant hotspots and compare to approved budgets when available. | Profile peak-load and long-duration sessions plus memory/network/AI/content-heavy scenarios; track changes against a retained baseline. |
| **Load / soak** | Run the Q1-approved load profile, even if it is only a single raid server with the approved number of clients. Record duration, client count, traffic, resource use, failures, disconnects, and recovery. No numeric load/soak pass can be claimed before profile and thresholds are approved. | Exercise approved peak concurrency, server fleet/allocation, soak duration, failure/recovery, and service capacity. |
| **Documentation** | Publish and review build/run instructions, scoped gameplay/interface contracts, test instructions, known gaps, telemetry/event definitions, profiling procedure, and operator/debug notes needed to reproduce the acceptance run. Verify each referenced command/path exists in the approved implementation. | Keep player-facing, support, operations, security/privacy, accessibility, localization, and release documentation complete for beta scope. |
| **Regression** | Establish a revision-tagged Q1 baseline. Add repeatable tests for every accepted critical journey and every fixed defect. Re-run the canonical suite on each candidate; compare results to baseline and report changed/removed tests. Require zero unexplained regressions in accepted behavior. | Maintain regression coverage for all beta-critical journeys, data migrations, multiplayer contracts, performance trends, and release-blocking defects. |

### Multiplayer evidence checklist

For each Q1 multiplayer scenario, record topology and versions, number of
clients, server configuration, network conditions, setup/steps, expected
authority, observed outcome, logs/trace references, and pass/fail. Cover at
minimum:

1. A valid client joining and reaching the approved raid state.
2. A scoped gameplay state change originating at a client and confirmed by
   server authority and the other connected client(s).
3. An invalid or unauthorized state-change request rejected or safely ignored
   by the server, with no authoritative state corruption.
4. A client disconnect/leave and resulting server/remaining-client state.
5. Reconnect/recovery only if the Q1 contract supports it; otherwise record as
   a scoped exclusion and carry it to the relevant later gate.

These scenarios do not set a maximum supported player count or latency budget;
those are Q0 decisions.

## 4. Numeric targets and environment decisions required

The following are explicit release blockers where applicable. QA records the
decision, source/approver, date, and test method before converting measurements
into pass/fail budgets:

- **Build/toolchain:** exact Unreal 5.8 source revision, supported Windows
  compiler/SDK versions, build configurations/targets, required plugins,
  licensing/access, CI agent image, build command, and artifact provenance.
  A local baseline editor build exists, but its engine patch and build
  environment must be made reproducible before qualifying a clean build.
- **Raid scale/network:** supported clients per raid/server, concurrent raids,
  test topology, geographic/latency/loss conditions, bandwidth and replication
  budgets, and recovery behavior.
- **Runtime performance:** target client/server hardware and platform; frame
  time/FPS, server tick/frame time, CPU, memory, bandwidth, startup/loading,
  hitch, and soak thresholds. Specify percentiles, measurement windows, and
  acceptable variance where relevant.
- **Load/reliability:** peak load, soak duration, failure injection, recovery
  time, availability, crash/error-rate, and backend service objectives.
- **Security:** severity rubric, treatment SLA, acceptable residual risks, and
  release-blocking finding policy. This plan's minimum release rule is no open
  exploitable critical issue; high-risk findings require documented security
  owner disposition before release.
- **Telemetry/privacy:** event coverage, sampling, retention, access, personal
  data boundaries, alert thresholds, and ownership.
- **Beta content/product scope:** content acceptance/quality rubric,
  localization and accessibility measures, and how the 100-hour progression
  path is evidenced.

Until decided, report measured values and constraints as **informational /
target TBD**. Do not claim a pass based on an unapproved target, and do not
fabricate a toolchain or run result.

## 5. Beta criterion traceability

Use this checklist for Q3. The stated counts and capabilities come from the
beta-ready criteria; a listed item is a required criterion, not evidence that
it exists. Assign an owner and link current test/review evidence for every row.

| Beta requirement | Acceptance evidence |
|---|---|
| Playable beginning, mid game, and end game; at least a 100-hour progression path | Versioned progression/critical-path specification and end-to-end play evidence; define and approve how hours are measured and validated. |
| Twelve complete maps; twenty bosses | Validated content inventory, unique IDs/schema checks, production review, and playable evidence for each required item. |
| Faction and quest progression; functional economy; player marketplace; hideout; crafting; insurance | Cross-system functional and persistence tests, transaction/authorization review, regression coverage, and owner-approved balance/acceptance evidence. |
| Dedicated servers and matchmaking | Packaged server and allocation/matchmaking integration, multiplayer/load/recovery evidence against approved scale targets. |
| Friends, guilds, and voice | Permission, membership, functional, abuse/privacy, and supported-platform integration evidence. |
| AI and dynamic events | Functional gameplay, authoritative behavior, load/performance, telemetry, and regression evidence. |
| Persistence, telemetry, crash reporting | Durable-state/migration/recovery tests, event/alert validation, crash-reporting privacy/access review, and operational evidence. |
| Accessibility, settings, localization framework, controller support | Approved acceptance matrix and verification across required input, accessibility, settings, and localization workflows. |
| No placeholder assets, missing UI, missing systems, or mock-data dependencies | Content/UI/system inventory review and runtime verification against production-backed data sources; zero unresolved placeholders or missing required scope. |
| All blockers resolved | Reviewed blocker register with no unresolved release blockers; accepted risks are explicitly signed by accountable owners and do not waive mandatory criteria. |

If beta criteria evolve, update the traceability table through review and
preserve the prior approved version for release auditability.

## 6. Evidence package and verdict

For each stage, QA assembles one reviewable evidence package (CI artifacts or
the approved evidence store; do not put credentials or sensitive player data
in reports) containing:

- Source revision, engine/submodule revision, tool versions, OS/agent image,
  hardware, build configuration, and artifact identifiers/checksums.
- Approved scope and requirement-to-test traceability; exact commands,
  timestamps, exit codes, pass/fail/skip counts, and machine-readable reports.
- Startup/build/test logs, multiplayer topology and scenario results, static
  analysis output, security/exploit findings and disposition, load results,
  telemetry validation, and profiling traces/references.
- Known gaps, target-TBD measurements, deviations, flaky/retried tests,
  waivers/accepted risks with named approver and expiry, defect links, and
  retest evidence.
- Documentation and regression baseline references.

Use a stage verdict of **PASS**, **FAIL**, **BLOCKED**, or **NOT RUN**. PASS is
allowed only when all required stage checks have evidence, the required
measurable gates pass, all applicable numeric targets are approved and met,
and no unresolved blocker remains. BLOCKED/NOT RUN must name the missing
toolchain, decision, test, or evidence; neither grants feature completion.

## 7. Current qualification status

**No acceptance verdict is issued.** An incremental baseline editor build
succeeded locally using the Windows C++ toolchain, an engine patch now included
in the pinned submodule commit, and a shortened drive path. This is not a
clean-checkout build or evidence that integrated gameplay compiles or runs.
Engine-independent service and rules tests exist, but they do not establish a
playable networked raid.

The first playable map, authoritative gameplay-to-service integration, and
multiplayer runtime evidence remain outstanding. This plan does not claim that
any qualification gate, performance budget, security review, exploit review,
runtime telemetry signal, profile, or beta criterion has passed.
