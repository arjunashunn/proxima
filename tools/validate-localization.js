const fs = require("node:fs");
const path = require("node:path");

const root = path.resolve(__dirname, "..");
const catalogPath = path.join(root, "Localization", "ProximaUI.json");
const hudPath = path.join(root, "Source", "proxima", "UI", "ProximaRaidHUD.cpp");
const gameConfigPath = path.join(root, "Config", "DefaultGame.ini");
const catalog = JSON.parse(fs.readFileSync(catalogPath, "utf8"));
const hudSource = fs.readFileSync(hudPath, "utf8");
const gameConfig = fs.readFileSync(gameConfigPath, "utf8");
const errors = [];
const source = catalog.cultures?.[catalog.sourceLanguage];

if (!source || catalog.translationStatus?.[catalog.sourceLanguage] !== "source") {
  errors.push("source culture or source review status is missing");
}

for (const [culture, entries] of Object.entries(catalog.cultures ?? {})) {
  if (culture !== catalog.sourceLanguage && catalog.translationStatus?.[culture] !== "draft-unreviewed") {
    errors.push(`${culture} must remain explicitly marked draft-unreviewed`);
  }
  for (const [key, text] of Object.entries(entries)) {
    if (typeof text !== "string" || !text.trim()) {
      errors.push(`${culture}.${key} must have non-empty text`);
    }
    if (!source?.[key]) {
      errors.push(`${culture}.${key} has no source entry`);
      continue;
    }
    const placeholders = (value) => [...value.matchAll(/\{([A-Za-z][A-Za-z0-9_]*)\}/g)]
      .map((match) => match[1]).sort().join(",");
    if (placeholders(text) !== placeholders(source[key])) {
      errors.push(`${culture}.${key} has placeholder mismatch with source`);
    }
  }
}

const hudKeys = new Set([...hudSource.matchAll(/TEXT\("(hud\.[A-Za-z0-9_.]+)"\)/g)].map((match) => match[1]));
for (const key of hudKeys) {
  if (!source?.[key]) {
    errors.push(`HUD references missing source key ${key}`);
  }
}

const configuredCultures = [...gameConfig.matchAll(/^\+SupportedLanguages=([a-z-]+)$/gm)]
  .map((match) => match[1]);
const stagedCultures = new Set([...gameConfig.matchAll(/^\+CulturesToStage=([a-z-]+)$/gm)]
  .map((match) => match[1]));
for (const culture of configuredCultures) {
  if (!catalog.cultures?.[culture]) {
    errors.push(`configured culture ${culture} has no catalog`);
  }
  if (!stagedCultures.has(culture)) {
    errors.push(`configured culture ${culture} is not staged`);
  }
}

const directLocalizedHudDraw = hudSource.includes("DrawText(LocalizeRaidHudText(this, Text)");
const localizedVariableDraw = /const FString Localized\s*=\s*LocalizeRaidHudText\(this,\s*Text\)\s*;\s*DrawText\(Localized,/s.test(hudSource);
if (!directLocalizedHudDraw && !localizedVariableDraw) {
  errors.push("raid HUD main text path does not localize before drawing");
}
if (!hudSource.includes("Line = LocalizeRaidHudText(this, Line)")) {
  errors.push("raid HUD loot overlay does not localize before measuring/drawing");
}

if (errors.length) {
  console.error(errors.map((error) => `- ${error}`).join("\n"));
  process.exitCode = 1;
} else {
  console.log(`Localization source check passed: ${hudKeys.size} HUD keys; ${configuredCultures.join(", ")} configured.`);
}
