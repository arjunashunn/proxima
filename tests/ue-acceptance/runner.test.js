import test from 'node:test';
import assert from 'node:assert/strict';
import { resolve } from 'node:path';

import { evaluateRuntimeEvidence, parseArgs, preflight } from './run.js';

test('preflight is blocked by missing server target, executable, map and clients', () => {
  const result = preflight(resolve(process.cwd(), '../..'), {
    project: 'missing.uproject',
    serverTarget: 'missing-server.Target.cs',
    serverExecutable: 'missing-server.exe',
    serverArgs: [],
    mapFile: 'missing.umap',
    clients: [
      { executable: 'missing-client-1.exe', args: [], readyRegex: 'ready' },
      { executable: 'missing-client-2.exe', args: [], readyRegex: 'ready' }
    ],
    timeoutSeconds: 30,
    observables: {
      serverReady: 'server-ready',
      validJoin: 'join-valid',
      authoritativeStateChange: 'server-authoritative-change',
      invalidRequestRejected: 'invalid-request-rejected',
      disconnectProcessed: 'disconnect-processed'
    }
  });

  assert.equal(result.ok, false);
  assert.ok(result.blockers.some(item => item.includes('missing serverTarget')));
  assert.ok(result.blockers.some(item => item.includes('missing serverExecutable')));
  assert.ok(result.blockers.some(item => item.includes('missing mapFile')));
});

test('preflight rejects fewer than two real clients', () => {
  const result = preflight(resolve(process.cwd(), '../..'), {
    project: 'proxima.uproject',
    serverTarget: 'Source/proximaServer.Target.cs',
    serverExecutable: 'Binaries/Win64/proximaServer.exe',
    serverArgs: [],
    mapFile: 'Content/Test/TestMap.umap',
    clients: [],
    timeoutSeconds: 30,
    observables: {
      serverReady: 'server-ready',
      validJoin: 'join-valid',
      authoritativeStateChange: 'server-authoritative-change',
      invalidRequestRejected: 'invalid-request-rejected',
      disconnectProcessed: 'disconnect-processed'
    }
  });

  assert.equal(result.ok, false);
  assert.ok(result.blockers.includes('manifest.clients must declare at least two real client processes'));
});

test('arbitrary or vacuous matching output cannot produce a pass', () => {
  const verdict = evaluateRuntimeEvidence({
    allRegexesMatched: true,
    logs: [
      'validJoin=true',
      'authoritativeStateChange=true',
      'invalidRequestRejected=true',
      'disconnectProcessed=true'
    ],
    scenarioDriver: null,
    topology: null
  });

  assert.equal(verdict.status, 'BLOCKED');
  assert.equal(verdict.verdict, 'INCOMPLETE');
  assert.match(verdict.reason, /independently verifiable/i);
});

test('placeholder and legacy readiness markers are rejected', () => {
  const result = preflight(resolve(process.cwd(), '../..'), {
    project: 'proxima.uproject',
    serverTarget: 'Source/proximaServer.Target.cs',
    serverExecutable: 'Binaries/Win64/proximaServer.exe',
    serverArgs: [],
    mapFile: 'Content/Acceptance/ProximaAcceptance.umap',
    timeoutSeconds: 30,
    clients: [
      { executable: 'Binaries/Win64/proxima.exe', args: [], readyRegex: 'ENTER_READY' },
      { executable: 'Binaries/Win64/proxima.exe', args: [], readyRegex: 'ENTER_READY' }
    ],
    observables: { serverReady: 'ENTER_READY' }
  });

  assert.equal(result.ok, false);
  assert.ok(result.blockers.some(item => item.includes('legacy log-regex')));
  assert.ok(result.blockers.some(item => item.includes('legacy log marker')));
});

test('argument parsing rejects unknown flags and missing values', () => {
  assert.throws(() => parseArgs(['node', 'run.js', '--unknown']), /unknown argument/);
  assert.throws(() => parseArgs(['node', 'run.js', '--manifest']), /requires a value/);
  assert.deepEqual(parseArgs(['node', 'run.js', '--preflight', '--manifest', 'a.json']), {
    preflight: true,
    manifest: 'a.json'
  });
});

test('argument arrays reject non-string values', () => {
  const result = preflight(resolve(process.cwd(), '../..'), {
    project: 'proxima.uproject',
    serverTarget: 'Source/proximaServer.Target.cs',
    serverExecutable: 'Binaries/Win64/proximaServer.exe',
    serverArgs: ['-log', 123],
    mapFile: 'Content/Acceptance/ProximaAcceptance.umap',
    timeoutSeconds: 30,
    clients: [
      { executable: 'Binaries/Win64/proxima.exe', args: [false] },
      { executable: 'Binaries/Win64/proxima.exe', args: [] }
    ]
  });

  assert.ok(result.blockers.some(item => item.includes('must be a string')));
});
