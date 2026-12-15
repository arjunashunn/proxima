'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');

const root = path.join(__dirname, '..', '..');
const read = file => fs.readFileSync(path.join(root, ...file.split('/')), 'utf8');

test('only supported local UI events have caption labels', () => {
  const caption = read('Source/proxima/Accessibility/ProximaCaptionsComponent.cpp');
  const labels = [...caption.matchAll(/case EProximaAudioEvent::(\w+): return LOCTEXT/g)]
    .map(match => match[1]);
  assert.deepEqual(new Set(labels), new Set([
    'UiConfirm', 'UiCancel', 'ExtractionHoldStart', 'ExtractionHoldCancelled', 'ExtractionCompleted'
  ]));
  assert.match(caption, /default: return FText::GetEmpty\(\)/);
});

test('captions follow recorded local UI events without exposing world positions', () => {
  const audio = read('Source/proxima/Audio/ProximaAudioSubsystem.cpp');
  const header = read('Source/proxima/Audio/ProximaAudioSubsystem.h');
  const presenter = read('Source/proxima/Accessibility/ProximaCaptionsComponent.cpp');
  const hud = read('Source/proxima/UI/ProximaRaidHUD.cpp');
  const post = audio.split('bool UProximaAudioSubsystem::Post(')[1];
  assert.ok(post.indexOf('if (!Component)') < post.indexOf('OnEventPresented.Broadcast'));
  assert.ok(post.indexOf('RecentOccurrences.Add(OccurrenceId)') < post.indexOf('OnEventPresented.Broadcast'));
  assert.ok(post.indexOf('const FProximaAudioBinding PresentedBinding = *Binding') < post.indexOf('SpawnSound2D'));
  assert.match(header, /DECLARE_MULTICAST_DELEGATE_ThreeParams\(FProximaAudioPresented, EProximaAudioEvent, EProximaAudioCategory, EProximaAudioRoute\)/);
  assert.match(post, /OnEventPresented\.Broadcast\(PresentedBinding\.Event, PresentedBinding\.Category, PresentedBinding\.Route\)/);
  assert.match(presenter, /GetNumLocalPlayers\(\) == 1/);
  assert.match(presenter, /Category == EProximaAudioCategory::UI && Route == EProximaAudioRoute::Local2D/);
  assert.match(presenter, /IsSupported\(Category, Route\)/);
  assert.match(hud, /CreateDefaultSubobject<UProximaCaptionsComponent>/);
  assert.match(hud, /Captions && !IsGraphicsSettingsOpen\(\)[\s\S]*?Captions->Draw\(\*this, \*Canvas, ActionBottom\)/);
  assert.match(hud, /for \(const FProximaFrontendHitRegion& Region : FrontendLayout\.HitRegions\)[\s\S]*?FMath::Max\(ActionBottom, Region\.Bounds\.Max\.Y\)/);
  assert.match(hud, /Captions && !IsGraphicsSettingsOpen\(\)\) \{ Captions->Draw\(\*this, \*Canvas\); \}/);
});

test('text and FOV controls reach their real presentation consumers', () => {
  const settings = read('Source/proxima/Accessibility/ProximaAccessibilitySettings.cpp');
  const menu = read('Source/proxima/UI/ProximaGraphicsSettingsMenu.cpp');
  const hud = read('Source/proxima/UI/ProximaRaidHUD.cpp');
  const frontend = read('Source/proxima/UI/ProximaFrontendMenu.cpp');
  const character = read('Source/proxima/Player/ProximaCharacter.cpp');
  assert.match(settings, /SaveConfig\(CPF_Config, \*GGameUserSettingsIni\)/);
  assert.match(menu, /SaveCaptionsEnabled\(State\.bEditedCaptions\)/);
  assert.match(menu, /SaveFieldOfView\(State\.EditedFieldOfView\)/);
  assert.match(hud, /HudTextScale\(ProximaAccessibility::ReadMenuTextScale/);
  assert.match(frontend, /VisibleRange\(UE_ARRAY_COUNT\(Options\)/);
  assert.match(character, /PlayerController->IsLocalController\(\)[\s\S]*?ResolveFieldOfView/);
});

test('enlarged loot and frontend lists retain localization and navigation contracts', () => {
  const hud = read('Source/proxima/UI/ProximaRaidHUD.cpp');
  const loot = hud.split('void AProximaRaidHUD::DrawLootView(')[1];
  assert.ok(loot.indexOf('Line = LocalizeRaidHudText(this, Line)') < loot.indexOf('FitContentScale('));
  assert.match(loot, /FitContentScale\(ProximaAccessibility::ReadMenuTextScale/);
  assert.match(loot, /Captions->GetReservedHeight\(InCanvas\)/);

  const frontend = read('Source/proxima/UI/ProximaFrontendMenu.cpp');
  const social = frontend.split('case EProximaPrimaryMenuPage::Social:')[1]
    .split('case EProximaPrimaryMenuPage::RaidSelection:')[0];
  assert.match(social, /SocialView\.Entries\[SocialView\.Selected\]\.Label/);
  assert.match(social, /SelectedAcceptOperation\(Operation, SelectedId\)/);
  for (const action of ['SocialPreviousTab', 'SocialNextTab', 'SocialPreviousEntry', 'SocialNextEntry', 'SocialAccept', 'SocialRetry']) {
    assert.ok(social.includes(`EProximaFrontendHitAction::${action}`), action);
  }
  assert.match(frontend, /FVector2D\(X, YPos\), FVector2D\(X \+ ButtonWidth, YPos \+ ButtonHeight\)/);
  assert.match(frontend, /Canvas->SizeX \* 0\.41f/);
  assert.match(frontend, /const float X = Width \* 0\.615f/);
  for (const height of [320, 480, 720, 1080]) {
    const width = height * 16 / 9;
    const textRight = width * (0.12 + 0.41);
    const buttonLeft = width * 0.615;
    const buttonBottom = height * 0.68 + Math.max(28, height * 0.052);
    const actionBottom = Math.max(height * 0.84, buttonBottom);
    assert.ok(textRight < buttonLeft, `social columns overlap at ${height}px`);
    assert.ok(buttonBottom <= actionBottom && buttonBottom <= height, `social buttons covered at ${height}px`);
  }
  const raid = frontend.split('case EProximaPrimaryMenuPage::RaidSelection:')[1]
    .split('case EProximaPrimaryMenuPage::Loading:')[0];
  assert.match(raid, /VisibleRange\(Options\.Num\(\), Frontend\.PrimaryMenuState\.SelectedOption/);
  assert.match(raid, /EProximaFrontendHitAction::RaidOption, Index/);
  const missions = frontend.split('case EProximaPrimaryMenuPage::MissionProviders:')[1]
    .split('case EProximaPrimaryMenuPage::Social:')[0];
  assert.match(missions, /Prior acceptance unresolved/);
  assert.match(missions, /EProximaFrontendHitAction::MissionRetry/);
});
