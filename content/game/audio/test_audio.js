'use strict';

const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const { RATE, SPECS, synthesize } = require('./generate');
const sha256 = data => crypto.createHash('sha256').update(data).digest('hex');

test('manifest and deterministic non-silent PCM sources', () => {
  const manifest = JSON.parse(fs.readFileSync(path.join(__dirname, 'manifest.json'), 'utf8'));
  assert.equal(manifest.schema, 1);
  assert.equal(manifest.assets.length, SPECS.length);
  assert.equal(new Set(manifest.assets.map(asset => asset.event)).size, SPECS.length);
  const hashes = new Set();
  for (const [index, spec] of SPECS.entries()) {
    const [event, route, category, duration] = spec;
    const entry = manifest.assets[index];
    assert.deepEqual([entry.event, entry.route, entry.category], [event, route, category]);
    assert.equal(entry.file, `${event}.wav`);
    assert.equal(entry.unreal_object, `/Game/game/audio/Imported/${event}.${event}`);
    const data = fs.readFileSync(path.join(__dirname, entry.file));
    assert.deepEqual(data, synthesize(spec));
    assert.equal(sha256(data), entry.sha256);
    hashes.add(entry.sha256);
    assert.equal(data.toString('ascii', 0, 4), 'RIFF');
    assert.equal(data.readUInt32LE(4), data.length - 8);
    assert.equal(data.toString('ascii', 8, 12), 'WAVE');
    assert.equal(data.toString('ascii', 12, 16), 'fmt ');
    assert.equal(data.readUInt32LE(16), 16);
    assert.equal(data.readUInt16LE(20), 1);
    assert.equal(data.readUInt16LE(22), 1);
    assert.equal(data.readUInt32LE(24), RATE);
    assert.equal(data.readUInt32LE(28), RATE * 2);
    assert.equal(data.readUInt16LE(32), 2);
    assert.equal(data.readUInt16LE(34), 16);
    assert.equal(data.toString('ascii', 36, 40), 'data');
    assert.equal(data.readUInt32LE(40), Math.round(duration * RATE) * 2);
    assert.equal(data.length, data.readUInt32LE(40) + 44);
    assert.equal(data.readInt16LE(44), 0);
    assert.equal(data.readInt16LE(data.length - 2), 0);
    let peak = 0, squares = 0;
    for (let offset = 44; offset < data.length; offset += 2) {
      const sample = data.readInt16LE(offset);
      peak = Math.max(peak, Math.abs(sample));
      squares += sample * sample;
    }
    assert.ok(peak < 32767);
    assert.ok(Math.sqrt(squares / ((data.length - 44) / 2)) > 100);
  }
  assert.equal(hashes.size, SPECS.length);
});

test('native semantic routes match manifest', () => {
  const source = fs.readFileSync(path.join(__dirname, '..', '..', '..', 'Source', 'proxima',
    'Audio', 'ProximaAudioSubsystem.cpp'), 'utf8');
  const contract = source.split('bool MatchesContract')[1].split('bool ProximaAudio::IsValidSettings')[0];
  const actual = {};
  const regex = /((?:\s*case EProximaAudioEvent::\w+:\s*)+)return Binding\.Route == EProximaAudioRoute::(\w+) && Binding\.Category == EProximaAudioCategory::(\w+);/g;
  for (const [, cases, route, category] of contract.matchAll(regex)) {
    for (const [, event] of cases.matchAll(/case EProximaAudioEvent::(\w+):/g)) {
      assert.equal(actual[event], undefined);
      actual[event] = [route, category];
    }
  }
  const expected = Object.fromEntries(SPECS.map(([event, route, category]) => [event, [route, category]]));
  assert.deepEqual(actual, expected);
});

test('default bank, menu and door hooks respect the event contract', () => {
  const root = path.join(__dirname, '..', '..', '..');
  const source = fs.readFileSync(path.join(root, 'Source', 'proxima', 'Audio', 'ProximaAudioSubsystem.cpp'), 'utf8');
  const table = source.split('const FDefaultSound DefaultSounds[] = {')[1].split('};')[0];
  const defaults = [...table.matchAll(/\{EProximaAudioEvent::(\w+), TEXT\("(\w+)"\), EProximaAudioRoute::(\w+), EProximaAudioCategory::(\w+)\}/g)];
  assert.deepEqual(defaults.map(([, event, name, route, category]) => [event, name, route, category]),
    SPECS.map(([event, route, category]) => [event, event, route, category]));
  assert.match(source, /if \(!BoundBank && !bTriedDefaultBank\)\s*\{\s*TryBindDefaultBank\(\)/);
  assert.match(source, /Sound->NumChannels != 1 \|\| Sound->IsLooping\(\)/);
  assert.match(source, /\/Game\/game\/audio\/Imported\/%s\.%s/);
  const door = fs.readFileSync(path.join(root, 'Source', 'proxima', 'Interaction', 'ProximaDoor.cpp'), 'utf8');
  const mutation = door.split('bool AProximaDoor::SetDoorOpenOnServer')[1].split('void AProximaDoor::MulticastDoorAudio_Implementation')[0];
  assert.ok(mutation.indexOf('Clearance != EDoorClearance::Clear') < mutation.indexOf('bIsOpen = bOpen'));
  assert.match(mutation, /bIsOpen == bOpen[\s\S]*return true;[\s\S]*bIsOpen = bOpen;[\s\S]*MulticastDoorAudio\(bOpen\)/);
  const playback = door.split('void AProximaDoor::MulticastDoorAudio_Implementation')[1].split('void AProximaDoor::ResetInteractionAttemptOnServer')[0];
  assert.match(playback, /NM_DedicatedServer/);
  assert.match(playback, /PostWorld\(bOpened \? EProximaAudioEvent::DoorOpened : EProximaAudioEvent::DoorClosed/);
  assert.doesNotMatch(door.split('void AProximaDoor::OnRep_DoorState')[1], /PostWorld|MulticastDoorAudio/);
  const header = fs.readFileSync(path.join(root, 'Source', 'proxima', 'Interaction', 'ProximaDoor.h'), 'utf8');
  assert.match(header, /UFUNCTION\(NetMulticast, Unreliable\)\s*void MulticastDoorAudio/);
  const ui = fs.readFileSync(path.join(root, 'Source', 'proxima', 'UI', 'ProximaFrontendInput.cpp'), 'utf8');
  assert.match(ui, /Controller->IsLocalController\(\)/);
  assert.match(ui, /Controller->GetLocalPlayer\(\)/);
  assert.match(ui, /Selected\.Action == EProximaFrontendHitAction::Back[\s\S]*?EProximaAudioEvent::UiCancel : EProximaAudioEvent::UiConfirm/);
  assert.match(ui, /void AProximaRaidHUD::PrimaryMenuAccept\(\)[\s\S]*?PlayMenuInputSound\(PrimaryMenuInputOwner\.Get\(\), EProximaAudioEvent::UiConfirm\)/);
  assert.match(ui, /void AProximaRaidHUD::PrimaryMenuBack\(\)[\s\S]*?PlayMenuInputSound\(PrimaryMenuInputOwner\.Get\(\), EProximaAudioEvent::UiCancel\)/);
});

test('gameplay observer is local, unbinds, and requires confirmed signals', () => {
  const file = path.join(__dirname, '..', '..', '..', 'Source', 'proxima', 'Audio',
    'ProximaGameplayAudioSubsystem.cpp');
  const source = fs.readFileSync(file, 'utf8');
  assert.match(source, /GetFirstGamePlayer\(\)/);
  assert.match(source, /Controller->IsLocalController\(\)/);
  assert.match(source, /World->GetNetMode\(\) != NM_DedicatedServer/);
  assert.match(source, /OnAcceptedShot\.AddDynamic/);
  assert.match(source, /OnAcceptedShot\.RemoveDynamic/);
  assert.doesNotMatch(source, /OnActionResolved\.AddDynamic/);
  assert.match(source, /!Shot\.ShotId\.IsValid\(\).*?!Shot\.RaidInstanceId\.IsValid\(\)/s);
  assert.match(source, /Movement->IsMovingOnGround\(\)/);
  assert.match(source, /Travel > 1200\.0f \* DeltaTime \+ 20\.0f/);
  assert.match(source, /Key\.Value == Result\.IdempotencyKey\.Value/);
  assert.match(source, /Result\.RaidInstanceId\.Value == CurrentRaid\.Value/);
  assert.match(source, /Result\.Outcome == EProximaRaidOutcome::Extracted/);
  assert.match(source, /LastAttempt == AttemptId/);
});
