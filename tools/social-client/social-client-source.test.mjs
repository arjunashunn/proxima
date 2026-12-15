// Offline source/contract checks, not C++ execution or Unreal runtime evidence.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import test from 'node:test';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const social = path.join(root, 'Source', 'proxima', 'Social');
const read = (file) => readFileSync(path.join(social, file), 'utf8');
const protocol = read('ProximaSocialProtocol.cpp');
const client = read('ProximaSocialSubsystem.cpp');
const transport = read('ProximaSocialTransport.cpp');
const http = readFileSync(path.join(root, 'services', 'social', 'src', 'http-api.js'), 'utf8');
const matches = (text, regex) => [...text.matchAll(regex)].map((match) => match[1]);

test('every real HTTP route has a corresponding client contract', () => {
  const clientRoutes = new Set(matches(protocol, /TEXT\("(\/v1\/[^"]+)"\)/g));
  const serverRoutes = new Set(matches(http, /\['(?:GET|POST) (\/v1\/[^']+)'/g));
  assert.deepEqual(clientRoutes, serverRoutes);
});

test('every read and mutation enum has an explicit supported contract case', () => {
  const header = read('ProximaSocialSubsystem.h');
  for (const name of ['EProximaSocialRead', 'EProximaSocialMutation']) {
    const body = header.match(new RegExp(`enum class ${name}[^\\{]*\\{([^}]+)\\}`))[1].replace(/\/\/[^\n]*/g, '');
    for (const value of body.match(/\b[A-Z]\w*\b/g)) {
      assert.ok(protocol.includes(`case ${name}::${value}:`), value);
    }
  }
});

test('journal serialization contains only allowlisted non-secret recovery fields', () => {
  const save = client.split('bool UProximaSocialSubsystem::SaveJournal() const')[1]
    .split('bool UProximaSocialSubsystem::LoadJournal()')[0];
  assert.deepEqual(new Set(matches(save, /Root->Set\w+Field\(TEXT\("([^"]+)"\)/g)),
    new Set(['version', 'binding', 'origin', 'operation', 'primary', 'secondary', 'key']));
  for (const forbidden of ['Bearer', 'Authorization', 'Token', 'Credential', 'PendingJson']) {
    assert.ok(!save.includes(forbidden), forbidden);
  }
  assert.ok(client.indexOf('if (!SaveJournal())') < client.indexOf('return Start(Route, Json, true'));
  assert.ok(client.includes('Origin != ServiceOrigin'));
  assert.ok(client.includes('Binding != ContextBinding.ToString'));
  assert.ok(client.includes('Path + TEXT(".pending")'));
});

test('credential transport is isolated and redirect policy is set before authorization', () => {
  assert.ok(transport.includes('WINHTTP_OPTION_REDIRECT_POLICY_NEVER'));
  assert.ok(transport.includes('WINHTTP_DISABLE_AUTHENTICATION'));
  assert.ok(transport.includes('WINHTTP_DISABLE_COOKIES'));
  assert.ok(transport.indexOf('WINHTTP_OPTION_REDIRECT_POLICY_NEVER') < transport.indexOf('Authorization: Bearer'));
  for (const forbidden of ['SECURITY_FLAG_IGNORE', 'UE_LOG(', 'PROXIMA_SERVICE_TOKEN',
    'ProximaGameApiSubsystem', 'CommandLine', 'GetEnvironmentVariable']) {
    assert.ok(!(client + transport).includes(forbidden), forbidden);
  }
  assert.ok(protocol.includes('Host == TEXT("127.0.0.1") || Host == TEXT("[::1]")'));
});

test('cancellation and context fences guard weak game-thread completions', () => {
  for (const guard of ['Ticket->bCancelled.load()', 'RequestGeneration != Generation || !IsAuthenticated()',
    'WeakThis.Get()', 'ENamedThreads::GameThread', 'FWorldDelegates::OnWorldCleanup.Remove']) {
    assert.ok(client.includes(guard), guard);
  }
  const clear = client.split('void UProximaSocialSubsystem::ClearAuthenticatedSession()')[1]
    .split('void UProximaSocialSubsystem::Deinitialize()')[0];
  assert.ok(clear.includes('++SessionGeneration;'));
  assert.ok(clear.indexOf('Bearer.Reset()') < clear.indexOf('OnStateChanged.Broadcast()'));
  const load = client.split('bool UProximaSocialSubsystem::LoadJournal()')[1]
    .split('bool UProximaSocialSubsystem::RemoveJournal()')[0];
  assert.ok(load.includes('bPendingAttempted = true;'));
  assert.ok(client.includes('bMutation && !bPendingAttempted'));
  assert.ok(client.includes('IsDefinitiveFirstDenial(bOriginalAttempt, Result)'));
});

test('private block state and arbitrary service error bodies are never surfaced', () => {
  assert.match(protocol, /Code == TEXT\("BLOCKED"\).*Result.ErrorCode = TEXT\("NOT_FOUND_OR_HIDDEN"\)/);
  assert.ok(!protocol.includes('FName(*Code)'));
  assert.equal(protocol.split('Result.Body = Body;').length - 1, 1);
});
