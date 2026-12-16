import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import {
  createGameApiServer,
  createLocalBearerAuthenticator,
  createLocalPlayerStore,
  createLocalRaidAdmissionProvider,
  loadShipboardCatalog,
} from '../src/index.js';

const HERE = dirname(fileURLToPath(import.meta.url));
const PLAYER_TOKEN = 'beta-player-token-random-high-entropy-0001';
const PLAYER_TWO_TOKEN = 'beta-player-two-token-random-high-entropy-0003';
const SERVER_TOKEN = 'beta-server-token-random-high-entropy-0002';

function authHeaders(token, extra = {}) {
  return { Authorization: `Bearer ${token}`, ...extra };
}

function createMultiAccountAuthenticator() {
  return Object.freeze({
    mode: 'local-listen-server',
    authenticate(credential) {
      if (credential === PLAYER_TOKEN) {
        return {
          id: 'account-beta-1',
          kind: 'local_player',
          trusted: true,
          accountId: 'account-beta-1',
          characterId: 'character-beta-1',
        };
      }
      if (credential === PLAYER_TWO_TOKEN) {
        return {
          id: 'account-beta-2',
          kind: 'local_player',
          trusted: true,
          accountId: 'account-beta-2',
          characterId: 'character-beta-2',
        };
      }
      if (credential === SERVER_TOKEN) {
        return {
          id: 'local_server:account-beta-1',
          kind: 'local_listen_server',
          trusted: true,
          accountId: 'account-beta-1',
          characterId: 'character-beta-1',
        };
      }
      return null;
    },
  });
}

async function startFixture(t, { dbFilename = null, multiAccount = false } = {}) {
  const directory = dbFilename ? null : mkdtempSync(join(HERE, '.beta-systems-'));
  const filename = dbFilename ?? join(directory, 'local-player.sqlite');
  const gameplayCatalog = loadShipboardCatalog();
  const store = createLocalPlayerStore(filename, { catalog: gameplayCatalog });
  store.ensureStarterGrant('account-beta-1');
  const authenticator = multiAccount
    ? createMultiAccountAuthenticator()
    : createLocalBearerAuthenticator({
      playerToken: PLAYER_TOKEN,
      serverToken: SERVER_TOKEN,
      accountId: 'account-beta-1',
      characterId: 'character-beta-1',
    });
  let raidCounter = 0;
  const admissionProvider = createLocalRaidAdmissionProvider(gameplayCatalog.raidConfigs, {
    ids: {
      next: (kind) => {
        if (kind === 'raid_instance') {
          raidCounter += 1;
          return `${String(raidCounter).padStart(32, '0')}`.replace(/^0{31}/, '1000000000000000000000000000000');
        }
        return `${kind}_${raidCounter + 1}`;
      },
    },
    catalogId: gameplayCatalog.catalogId,
    catalogVersion: gameplayCatalog.catalogVersion,
  });
  const server = createGameApiServer({
    mode: 'local-listen-server',
    authenticator,
    store,
    gameplayCatalog,
    admissionProvider,
  });
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  const baseUrl = `http://127.0.0.1:${server.address().port}`;
  const close = async () => {
    if (server.listening) {
      server.closeAllConnections?.();
      await new Promise((resolve) => server.close(resolve));
    }
    try { store.close(); } catch {}
    if (directory) rmSync(directory, { recursive: true, force: true });
  };
  t.after(close);
  return { baseUrl, filename, store, server, gameplayCatalog, close };
}

test('health/ready reports beta_systems and catalog/raids serves all 12 maps with full metadata', async (t) => {
  const { baseUrl } = await startFixture(t);

  const unauth = await fetch(`${baseUrl}/v1/economy/wallet`);
  assert.equal(unauth.status, 401);

  const readyRes = await fetch(`${baseUrl}/v1/health/ready`, { headers: authHeaders(PLAYER_TOKEN) });
  assert.equal(readyRes.status, 200);
  const ready = await readyRes.json();
  assert.equal(ready.ok, true);
  assert.equal(ready.beta_systems, true);
  assert.equal(ready.capabilities.beta_systems, true);
  for (const flag of [
    'economy', 'marketplace', 'hideout', 'crafting', 'insurance',
    'factions', 'quests', 'matchmaking', 'social', 'voice', 'world_catalog', 'telemetry',
  ]) {
    assert.equal(ready.capabilities[flag], true, `expected capability ${flag} to be true`);
  }

  const raidsRes = await fetch(`${baseUrl}/v1/catalog/raids`, { headers: authHeaders(PLAYER_TOKEN) });
  assert.equal(raidsRes.status, 200);
  const raids = await raidsRes.json();
  assert.equal(raids.maps.length, 12);
  for (const map of raids.maps) {
    assert.equal(typeof map.map_id, 'string');
    assert.equal(typeof map.display_name, 'string');
    assert.ok(['Beginning', 'Mid Game', 'End Game'].includes(map.tier));
    assert.ok(Number.isSafeInteger(map.recommended_level) && map.recommended_level >= 1);
    assert.ok(typeof map.size_km === 'number' && map.size_km > 0);
    assert.ok(Number.isSafeInteger(map.stories) && map.stories >= 1);
    assert.ok(Number.isSafeInteger(map.boss_count) && map.boss_count >= 1);
    assert.equal(Object.hasOwn(map, 'map_package'), false);
  }
});

test('economy wallet, traders, atomic buy & sell mutate SQLite credits and player stash', async (t) => {
  const { baseUrl } = await startFixture(t);

  const walletRes = await fetch(`${baseUrl}/v1/economy/wallet`, { headers: authHeaders(PLAYER_TOKEN) });
  assert.equal(walletRes.status, 200);
  const { wallet } = await walletRes.json();
  assert.equal(wallet.credits, 50000);
  assert.equal(wallet.level, 1);
  assert.equal(wallet.progression_tier, 'Beginning');
  assert.equal(typeof wallet.progression_hours, 'number');

  const tradersRes = await fetch(`${baseUrl}/v1/economy/traders?page=1&page_size=20&search=filter`, {
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(tradersRes.status, 200);
  const traders = await tradersRes.json();
  assert.equal(traders.traders.length, 12);
  assert.ok(traders.items.length >= 1);

  const buyRes = await fetch(`${baseUrl}/v1/economy/buy`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ definition_id: 'shipboard.salvage.filter_cartridge', quantity: 2 }),
  });
  assert.equal(buyRes.status, 200);
  const buy = await buyRes.json();
  assert.equal(buy.ok, true);
  assert.equal(buy.item.definition_id, 'shipboard.salvage.filter_cartridge');
  assert.equal(buy.item.quantity, 2);
  assert.equal(buy.wallet.credits, 50000 - buy.total_cost);

  // Purchased item must appear in /v1/profile/loadout stash
  const profile = await (await fetch(`${baseUrl}/v1/profile/loadout`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  assert.ok(profile.stash.some((item) => item.instance_id === buy.item.instance_id));

  // Sell 1 of the 2 purchased items
  const sellRes = await fetch(`${baseUrl}/v1/economy/sell`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ instance_id: buy.item.instance_id, quantity: 1 }),
  });
  assert.equal(sellRes.status, 200);
  const sell = await sellRes.json();
  assert.equal(sell.ok, true);
  assert.equal(sell.sold_quantity, 1);
  assert.equal(sell.wallet.credits, buy.wallet.credits + sell.payout_credits);
});

test('marketplace supports seeded liquidity purchase, escrow listing, cancellation, and player-to-player purchase', async (t) => {
  const { baseUrl } = await startFixture(t, { multiAccount: true });

  // 1. Seeded listings exist
  const listRes = await fetch(`${baseUrl}/v1/marketplace/listings?page=1&page_size=25`, {
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(listRes.status, 200);
  const listBody = await listRes.json();
  assert.ok(listBody.listings.length >= 10);

  // 2. Purchase a seeded listing
  const seeded = listBody.listings[0];
  const buySeededRes = await fetch(`${baseUrl}/v1/marketplace/listings/${seeded.listing_id}/purchase`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(buySeededRes.status, 200);
  const buySeeded = await buySeededRes.json();
  assert.equal(buySeeded.ok, true);
  assert.equal(buySeeded.item.definition_id, seeded.definition_id);

  // 3. List that stash item on the marketplace (escrows item + charges listing fee)
  const createRes = await fetch(`${baseUrl}/v1/marketplace/listings`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ instance_id: buySeeded.item.instance_id, unit_price: 900 }),
  });
  assert.equal(createRes.status, 201);
  const created = await createRes.json();
  assert.equal(created.listing.status, 'ACTIVE');
  assert.ok(created.listing.listing_fee > 0);

  // Confirm escrowed item left seller stash
  const profileEscrowed = await (await fetch(`${baseUrl}/v1/profile/loadout`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  assert.equal(profileEscrowed.stash.some((item) => item.instance_id === buySeeded.item.instance_id), false);

  // Seller cannot purchase own listing
  const selfBuy = await fetch(`${baseUrl}/v1/marketplace/listings/${created.listing.listing_id}/purchase`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(selfBuy.status, 409);

  // 4. Cancel listing returns item to stash
  const cancelRes = await fetch(`${baseUrl}/v1/marketplace/listings/${created.listing.listing_id}`, {
    method: 'DELETE',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(cancelRes.status, 200);
  const cancelled = await cancelRes.json();
  assert.equal(cancelled.status, 'CANCELLED');
  assert.equal(cancelled.returned_item.definition_id, seeded.definition_id);

  // 5. Re-list and have Player 2 purchase it atomically
  const relistRes = await fetch(`${baseUrl}/v1/marketplace/listings`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ instance_id: cancelled.returned_item.instance_id, unit_price: 750 }),
  });
  assert.equal(relistRes.status, 201);
  const relisted = await relistRes.json();
  const sellerBefore = relisted.wallet.credits;

  const p2BuyRes = await fetch(`${baseUrl}/v1/marketplace/listings/${relisted.listing.listing_id}/purchase`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TWO_TOKEN),
  });
  assert.equal(p2BuyRes.status, 200);
  const p2Buy = await p2BuyRes.json();
  assert.equal(p2Buy.ok, true);
  assert.equal(p2Buy.item.definition_id, seeded.definition_id);

  const sellerAfter = (await (await fetch(`${baseUrl}/v1/economy/wallet`, { headers: authHeaders(PLAYER_TOKEN) })).json()).wallet.credits;
  assert.equal(sellerAfter, sellerBefore + relisted.listing.total_price);
});

test('hideout stations upgrade stash capacity and crafting executes from 1,000+ recipes atomically', async (t) => {
  const { baseUrl } = await startFixture(t);

  const hideoutRes = await fetch(`${baseUrl}/v1/hideout/state`, { headers: authHeaders(PLAYER_TOKEN) });
  assert.equal(hideoutRes.status, 200);
  const hideout = await hideoutRes.json();
  assert.equal(hideout.stations.length, 8);
  assert.deepEqual(
    hideout.stations.map((s) => s.station_id).sort(),
    ['air_scrubber', 'armory_lathe', 'comms_array', 'hydro_synth', 'medbay', 'power_tap', 'stash_rack', 'workbench'],
  );
  assert.equal(hideout.effective_stash_capacity_slots, 20);

  // Upgrade stash_rack to level 1 -> +10 stash slots (20 -> 30)
  const upgradeRackRes = await fetch(`${baseUrl}/v1/hideout/stations/stash_rack/upgrade`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(upgradeRackRes.status, 200);
  const upgradedRack = await upgradeRackRes.json();
  assert.equal(upgradedRack.new_level, 1);
  assert.equal(upgradedRack.hideout.effective_stash_capacity_slots, 30);

  // Confirm /v1/profile/loadout reflects increased stash capacity
  const profile = await (await fetch(`${baseUrl}/v1/profile/loadout`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  assert.equal(profile.stash_capacity_slots, 30);

  // Upgrade workbench to level 1 so tier-1 workbench recipes become craftable
  const upgradeBenchRes = await fetch(`${baseUrl}/v1/hideout/stations/workbench/upgrade`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(upgradeBenchRes.status, 200);

  // Query 1,000+ crafting recipes
  const recipesRes = await fetch(`${baseUrl}/v1/crafting/recipes?station_id=workbench&page=1&page_size=20`, {
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(recipesRes.status, 200);
  const recipesBody = await recipesRes.json();
  assert.ok(recipesBody.total_catalog_recipes >= 1000, `expected >= 1000 recipes, got ${recipesBody.total_catalog_recipes}`);
  const targetRecipe = recipesBody.recipes.find((r) => r.required_station_level <= 1);
  assert.ok(targetRecipe, 'expected at least one level <= 1 workbench recipe');

  // Buy required ingredients for targetRecipe
  for (const ing of targetRecipe.ingredients) {
    const buyIng = await fetch(`${baseUrl}/v1/economy/buy`, {
      method: 'POST',
      headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
      body: JSON.stringify({ definition_id: ing.definition_id, quantity: ing.quantity }),
    });
    assert.equal(buyIng.status, 200, `failed to buy ingredient ${ing.definition_id}`);
  }

  // Execute craft atomically
  const craftRes = await fetch(`${baseUrl}/v1/crafting/execute`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ recipe_id: targetRecipe.recipe_id }),
  });
  assert.equal(craftRes.status, 200);
  const crafted = await craftRes.json();
  assert.equal(crafted.ok, true);
  assert.equal(crafted.crafted_item.definition_id, targetRecipe.output_definition_id);
  assert.ok(crafted.xp_gained > 0);
});

test('insurance insures loadout items and claims recovered items after real KIA raid loss', async (t) => {
  const { baseUrl } = await startFixture(t);

  const profileBefore = await (await fetch(`${baseUrl}/v1/profile/loadout`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  const insuredWeapon = profileBefore.loadout_items.find((i) => i.slot_id === 'weapon_primary');
  assert.ok(insuredWeapon);

  // Insure the starter weapon
  const insureRes = await fetch(`${baseUrl}/v1/insurance/insure`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ instance_ids: [insuredWeapon.instance_id] }),
  });
  assert.equal(insureRes.status, 200);
  const insured = await insureRes.json();
  assert.equal(insured.policies.length, 1);
  assert.equal(insured.policies[0].status, 'ACTIVE');

  // Admit to raid and suffer KIA loss
  const admitRes = await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/admission`, {
    method: 'POST',
    headers: authHeaders(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'ins-raid-admit-1' }),
  });
  assert.equal(admitRes.status, 200);
  const admission = await admitRes.json();

  const lossRes = await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/losses`, {
    method: 'POST',
    headers: authHeaders(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      result: {
        schemaVersion: 1,
        resultVersion: 1,
        raidInstanceId: admission.raid_instance_id,
        participantId: admission.participant_id,
        outcome: 'Killed',
        reason: 'PlayerEliminated',
        lootSnapshotRef: '',
        finalizedSequence: 2,
        idempotencyKey: 'ins-raid-loss-1',
      },
    }),
  });
  assert.equal(lossRes.status, 200);

  // Policies endpoint should detect lost item as RECOVERABLE
  const policiesRes = await fetch(`${baseUrl}/v1/insurance/policies`, { headers: authHeaders(PLAYER_TOKEN) });
  assert.equal(policiesRes.status, 200);
  const policies = await policiesRes.json();
  assert.equal(policies.claimable_policies.length, 1);
  assert.equal(policies.claimable_policies[0].instance_id, insuredWeapon.instance_id);

  // Claim insurance -> returns item back to player stash
  const claimRes = await fetch(`${baseUrl}/v1/insurance/claim`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({}),
  });
  assert.equal(claimRes.status, 200);
  const claimed = await claimRes.json();
  assert.equal(claimed.claimed_count, 1);
  assert.equal(claimed.claimed_items[0].instance_id, insuredWeapon.instance_id);

  const profileAfter = await (await fetch(`${baseUrl}/v1/profile/loadout`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  assert.ok(profileAfter.stash.some((item) => item.instance_id === insuredWeapon.instance_id));
});

test('factions, 500+ quests accept/claim rewards atomically and respect security probation', async (t) => {
  const { baseUrl } = await startFixture(t);

  const factionsRes = await fetch(`${baseUrl}/v1/factions/standing`, { headers: authHeaders(PLAYER_TOKEN) });
  assert.equal(factionsRes.status, 200);
  const factionsBody = await factionsRes.json();
  assert.equal(factionsBody.factions.length, 12);
  assert.ok(factionsBody.factions.every((f) => f.tier === 'Neutral' && Array.isArray(f.unlocked_perks)));

  const questsRes = await fetch(`${baseUrl}/v1/quests/catalog?tier=Beginning&page=1&page_size=20`, {
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(questsRes.status, 200);
  const questsBody = await questsRes.json();
  assert.ok(questsBody.total_chains >= 100, `expected >= 100 quest chains, got ${questsBody.total_chains}`);
  assert.ok(questsBody.total_quests >= 500, `expected >= 500 quests, got ${questsBody.total_quests}`);
  const firstQuest = questsBody.quests[0];
  const secondQuest = questsBody.quests[1];
  assert.equal(firstQuest.status, 'AVAILABLE');

  // Accept first quest
  const acceptRes = await fetch(`${baseUrl}/v1/quests/${firstQuest.quest_id}/accept`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(acceptRes.status, 200);
  assert.equal((await acceptRes.json()).quest.status, 'ACTIVE');

  // Cannot claim before completion
  const earlyClaim = await fetch(`${baseUrl}/v1/quests/${firstQuest.quest_id}/claim`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(earlyClaim.status, 409);

  // Progress quest to COMPLETED
  const progRes = await fetch(`${baseUrl}/v1/quests/${firstQuest.quest_id}/progress`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ complete: true }),
  });
  assert.equal(progRes.status, 200);
  assert.equal((await progRes.json()).quest.status, 'COMPLETED');

  // Claim quest rewards -> grants XP, credits, standing, and items atomically
  const claimRes = await fetch(`${baseUrl}/v1/quests/${firstQuest.quest_id}/claim`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(claimRes.status, 200);
  const claimed = await claimRes.json();
  assert.equal(claimed.status, 'CLAIMED');
  assert.ok(claimed.rewards_granted.xp > 0);
  assert.ok(claimed.rewards_granted.credits > 0);
  assert.ok(claimed.rewards_granted.standing > 0);
  assert.ok(claimed.rewards_granted.items.length >= 1);
  assert.equal(claimed.wallet.credits, 50000 + claimed.rewards_granted.credits);

  // Duplicate claim rejected
  const dupClaim = await fetch(`${baseUrl}/v1/quests/${firstQuest.quest_id}/claim`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(dupClaim.status, 409);

  // Trigger Security Probation via Civilian death -> must block accepting secondQuest!
  const admit = await (await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/admission`, {
    method: 'POST',
    headers: authHeaders(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'probation-admit-1' }),
  })).json();
  const profile = await (await fetch(`${baseUrl}/v1/profile/loadout`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  const weapon = profile.loadout_items.find((i) => i.slot_id === 'weapon_primary');
  const deathRes = await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/deaths`, {
    method: 'POST',
    headers: authHeaders(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      event_id: '20000000000000000000000000000001',
      raid_instance_id: admit.raid_instance_id,
      victim: { entity_id: '30000000000000000000000000000001', role: 'Civilian' },
      instigator_player_id: admit.participant_id,
      weapon: { instance_id: weapon.instance_id, definition_id: weapon.definition_id },
      damage: 85,
      final_damage_source: 'BallisticHitscan',
      equipment_items: [],
    }),
  });
  assert.equal(deathRes.status, 200);

  const blockedAccept = await fetch(`${baseUrl}/v1/quests/${secondQuest.quest_id}/accept`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(blockedAccept.status, 409);
  assert.equal((await blockedAccept.json()).error.code, 'SECURITY_PROBATION_ACTIVE');
});

test('matchmaking, social friends/guilds, voice, world bosses/events, telemetry & durability across restart', async (t) => {
  const first = await startFixture(t);

  // Matchmaking queue -> poll -> cancel
  const queueRes = await fetch(`${first.baseUrl}/v1/matchmaking/queue`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ map_id: 'ship_command_deck', region: 'us-west-local' }),
  });
  assert.equal(queueRes.status, 201);
  const queued = await queueRes.json();
  assert.equal(queued.ticket.status, 'ALLOCATED');
  assert.equal(queued.ticket.map_id, 'ship_command_deck');
  assert.ok(queued.ticket.allocation.endpoint);
  assert.ok(queued.ticket.allocation.admission_grant);

  const pollRes = await fetch(`${first.baseUrl}/v1/matchmaking/tickets/${queued.ticket.ticket_id}`, {
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(pollRes.status, 200);
  assert.equal((await pollRes.json()).ticket.ticket_id, queued.ticket.ticket_id);

  const cancelMmRes = await fetch(`${first.baseUrl}/v1/matchmaking/tickets/${queued.ticket.ticket_id}`, {
    method: 'DELETE',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(cancelMmRes.status, 200);
  assert.equal((await cancelMmRes.json()).status, 'CANCELLED');

  // Social: friends + guild + guild member + remove friend
  const addFriendRes = await fetch(`${first.baseUrl}/v1/social/friends`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ friend_account_id: 'account-ally-7', display_name: 'Kira Vance', party_invite: true }),
  });
  assert.equal(addFriendRes.status, 201);

  const guildRes = await fetch(`${first.baseUrl}/v1/social/guilds`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ name: 'Annulus Vanguard', tag: 'ANVL' }),
  });
  assert.equal(guildRes.status, 201);
  const { guild } = await guildRes.json();

  const memberRes = await fetch(`${first.baseUrl}/v1/social/guilds/${guild.guild_id}/members`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ member_account_id: 'account-ally-7', role: 'OFFICER' }),
  });
  assert.equal(memberRes.status, 200);
  assert.equal((await memberRes.json()).members.length, 2);

  const socialOverview = await (await fetch(`${first.baseUrl}/v1/social/overview`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  assert.equal(socialOverview.friends.length, 1);
  assert.equal(socialOverview.guilds.length, 1);

  const delFriendRes = await fetch(`${first.baseUrl}/v1/social/friends/account-ally-7`, {
    method: 'DELETE',
    headers: authHeaders(PLAYER_TOKEN),
  });
  assert.equal(delFriendRes.status, 200);

  // Voice session & channel switch
  const voiceInitial = await (await fetch(`${first.baseUrl}/v1/voice/session`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  assert.equal(voiceInitial.channel, 'proximity');
  assert.ok(voiceInitial.channel_token.startsWith('pv1.'));

  const voiceUpdateRes = await fetch(`${first.baseUrl}/v1/voice/channel`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ channel: 'squad', self_muted: false, push_to_talk: true }),
  });
  assert.equal(voiceUpdateRes.status, 200);
  const voiceUpdated = await voiceUpdateRes.json();
  assert.equal(voiceUpdated.channel, 'squad');
  assert.equal(voiceUpdated.self_muted, false);
  assert.equal(voiceUpdated.push_to_talk, true);

  // World Bosses (20 bosses) & Dynamic Events (50+ events)
  const bossesBody = await (await fetch(`${first.baseUrl}/v1/world/bosses`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  assert.equal(bossesBody.bosses.length, 20);
  const filteredBosses = await (await fetch(`${first.baseUrl}/v1/world/bosses?map_id=ship_maintenance_bay`, {
    headers: authHeaders(PLAYER_TOKEN),
  })).json();
  assert.ok(filteredBosses.bosses.length >= 1);
  assert.ok(filteredBosses.bosses.every((b) => b.map_id === 'ship_maintenance_bay'));

  const eventsBody = await (await fetch(`${first.baseUrl}/v1/world/events`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  assert.ok(eventsBody.events.length >= 50, `expected >= 50 events, got ${eventsBody.events.length}`);
  const filteredEvents = await (await fetch(`${first.baseUrl}/v1/world/events?map_id=ship_command_deck`, {
    headers: authHeaders(PLAYER_TOKEN),
  })).json();
  assert.ok(filteredEvents.events.length >= 1);
  assert.ok(filteredEvents.events.every((e) => e.map_id === 'ship_command_deck'));

  // Telemetry & crash report ingestion
  const telRes = await fetch(`${first.baseUrl}/v1/telemetry/events`, {
    method: 'POST',
    headers: authHeaders(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      events: [
        { event_type: 'raid.fps_sample', severity: 'info', map_id: 'ship_command_deck', payload: { avg_fps: 118 } },
        { event_type: 'client.crash_report', severity: 'crash', map_id: 'ship_reactor_annulus', payload: { code: 'DX12_HUNG' } },
      ],
    }),
  });
  assert.equal(telRes.status, 201);
  const summary = await (await fetch(`${first.baseUrl}/v1/telemetry/summary`, { headers: authHeaders(PLAYER_TOKEN) })).json();
  assert.equal(summary.total_events, 2);
  assert.equal(summary.crash_count, 1);

  // Restart persistence test: close first server & reopen same SQLite DB
  const savedDbPath = first.filename;
  if (first.server.listening) {
    first.server.closeAllConnections?.();
    await new Promise((resolve) => first.server.close(resolve));
  }
  first.store.close();

  const restarted = await startFixture(t, { dbFilename: savedDbPath });
  const persistedVoice = await (await fetch(`${restarted.baseUrl}/v1/voice/session`, {
    headers: authHeaders(PLAYER_TOKEN),
  })).json();
  assert.equal(persistedVoice.channel, 'squad');
  const persistedSocial = await (await fetch(`${restarted.baseUrl}/v1/social/overview`, {
    headers: authHeaders(PLAYER_TOKEN),
  })).json();
  assert.equal(persistedSocial.guilds.length, 1);
  assert.equal(persistedSocial.guilds[0].name, 'Annulus Vanguard');
  const persistedTelemetry = await (await fetch(`${restarted.baseUrl}/v1/telemetry/summary`, {
    headers: authHeaders(PLAYER_TOKEN),
  })).json();
  assert.equal(persistedTelemetry.total_events, 2);
  await restarted.close();
});
