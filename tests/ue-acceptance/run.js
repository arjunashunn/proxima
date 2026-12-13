import { spawnSync } from 'node:child_process';
import { createHash, randomUUID } from 'node:crypto';
import {
  existsSync,
  mkdirSync,
  readFileSync,
  writeFileSync
} from 'node:fs';
import { dirname, isAbsolute, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const repositoryRoot = resolve(here, '..', '..');

export function parseArgs(argv) {
  const result = { preflight: false };
  for (let i = 2; i < argv.length; i += 1) {
    const argument = argv[i];
    if (argument === '--preflight') {
      result.preflight = true;
    } else if (argument === '--manifest') {
      if (i + 1 >= argv.length) throw new Error('--manifest requires a value');
      i += 1;
      result.manifest = argv[i];
    } else if (argument === '--evidence') {
      if (i + 1 >= argv.length) throw new Error('--evidence requires a value');
      i += 1;
      result.evidence = argv[i];
    } else {
      throw new Error(`unknown argument: ${argument}`);
    }
  }
  return result;
}

function absoluteFromRoot(root, value) {
  return isAbsolute(value) ? value : resolve(root, value);
}

function manifestHash(value) {
  return createHash('sha256').update(JSON.stringify(value)).digest('hex');
}

function makeEvidenceDirectory(requested) {
  const name = `run-${new Date().toISOString().replace(/[:.]/g, '-')}-${randomUUID().slice(0, 8)}`;
  const path = requested ? resolve(requested) : resolve(here, 'artifacts', name);
  mkdirSync(path, { recursive: true });
  return path;
}

function stringArray(value, label, errors) {
  if (!Array.isArray(value)) {
    errors.push(`${label} must be an array`);
    return;
  }
  for (let i = 0; i < value.length; i += 1) {
    if (typeof value[i] !== 'string') {
      errors.push(`${label}[${i}] must be a string`);
    }
  }
}

/**
 * Deliberately never derives a pass from text markers or combined process logs.
 * The future independent scenario verifier must prove action sequence, authority,
 * process identity, topology, and revision evidence outside this preflight runner.
 */
export function evaluateRuntimeEvidence(_scenarioEvidence) {
  return {
    status: 'BLOCKED',
    verdict: 'INCOMPLETE',
    reason: 'No independently verifiable scenario-driving and evidence contract is implemented'
  };
}

export function preflight(root, manifest) {
  const errors = [];
  if (!manifest || typeof manifest !== 'object') {
    return { ok: false, blockers: ['manifest must be a JSON object'] };
  }

  for (const field of ['project', 'serverTarget', 'serverExecutable', 'mapFile']) {
    if (typeof manifest[field] !== 'string' || manifest[field].length === 0) {
      errors.push(`manifest.${field} is required`);
    } else {
      const path = absoluteFromRoot(root, manifest[field]);
      if (!existsSync(path)) errors.push(`missing ${field}: ${manifest[field]}`);
    }
  }

  stringArray(manifest.serverArgs, 'manifest.serverArgs', errors);
  if (!Number.isInteger(manifest.timeoutSeconds) || manifest.timeoutSeconds < 1) {
    errors.push('manifest.timeoutSeconds must be a positive integer');
  }

  if (!Array.isArray(manifest.clients) || manifest.clients.length < 2) {
    errors.push('manifest.clients must declare at least two real client processes');
  } else {
    manifest.clients.forEach((client, index) => {
      if (!client || typeof client !== 'object') {
        errors.push(`manifest.clients[${index}] must be an object`);
        return;
      }
      if (typeof client.executable !== 'string' || client.executable.length === 0) {
        errors.push(`manifest.clients[${index}].executable is required`);
      } else if (!existsSync(absoluteFromRoot(root, client.executable))) {
        errors.push(`missing manifest.clients[${index}].executable: ${client.executable}`);
      }
      stringArray(client.args, `manifest.clients[${index}].args`, errors);
    });
  }

  // This harness will not accept regex/readiness fields as an acceptance result.
  if (manifest.observables !== undefined) {
    errors.push('legacy log-regex observables are not an independently verifiable acceptance contract');
  }
  if (manifest.readyRegex !== undefined) {
    errors.push('legacy readiness regex fields are not accepted');
  }
  if (Array.isArray(manifest.clients)) {
    manifest.clients.forEach((client, index) => {
      if (client && client.readyRegex !== undefined) {
        errors.push(`manifest.clients[${index}].readyRegex is a legacy log marker, not independent acceptance evidence`);
      }
    });
  }

  const runtimeBlockers = [
    'runtime multiplayer acceptance is INCOMPLETE: no independently verifiable scenario driver/verifier exists'
  ];
  return {
    ok: errors.length === 0,
    blockers: [...errors, ...runtimeBlockers],
    prerequisiteBlockers: errors.filter(error => error !== 'legacy log-regex observables are not an independently verifiable acceptance contract'
      && error !== 'legacy readiness regex fields are not accepted'
      && !error.includes('is a legacy log marker'))
  };
}

function gitRevision(directory) {
  const result = spawnSync('git', ['-C', directory, 'rev-parse', 'HEAD'], { encoding: 'utf8' });
  return result.status === 0 ? result.stdout.trim() : null;
}

async function main() {
  let args;
  try {
    args = parseArgs(process.argv);
  } catch (error) {
    const evidenceDir = makeEvidenceDirectory();
    const evidence = {
      status: 'BLOCKED',
      verdict: 'INCOMPLETE',
      reason: error.message,
      startedAt: new Date().toISOString()
    };
    writeFileSync(join(evidenceDir, 'evidence.json'), JSON.stringify(evidence, null, 2));
    console.error(`BLOCKED/INCOMPLETE: ${error.message}`);
    process.exitCode = 3;
    return;
  }

  const manifestPath = args.manifest
    ? (isAbsolute(args.manifest)
      ? args.manifest
      : (existsSync(resolve(process.cwd(), args.manifest))
        ? resolve(process.cwd(), args.manifest)
        : resolve(here, args.manifest)))
    : join(here, 'acceptance.example.json');
  let manifest;
  try {
    manifest = JSON.parse(readFileSync(manifestPath, 'utf8'));
  } catch (error) {
    const evidenceDir = makeEvidenceDirectory(args.evidence);
    const evidence = {
      status: 'BLOCKED',
      verdict: 'INCOMPLETE',
      reason: `cannot read acceptance manifest ${manifestPath}: ${error.message}`,
      startedAt: new Date().toISOString(),
      manifestPath
    };
    writeFileSync(join(evidenceDir, 'evidence.json'), JSON.stringify(evidence, null, 2));
    console.error(`BLOCKED/INCOMPLETE: ${evidence.reason}`);
    process.exitCode = 3;
    return;
  }

  const result = preflight(repositoryRoot, manifest);
  const evidenceDir = makeEvidenceDirectory(args.evidence);

  if (args.preflight) {
    if (result.prerequisiteBlockers.length > 0) {
      const evidence = {
        status: 'BLOCKED',
        verdict: 'INCOMPLETE',
        blockers: result.prerequisiteBlockers,
        startedAt: new Date().toISOString(),
        manifestPath,
        manifestHash: manifestHash(manifest),
        mainCheckoutRevision: gitRevision(repositoryRoot),
        projectUnderTest: 'NOT ESTABLISHED',
        projectUnderTestRevision: null,
        revisionCaveat: 'The main checkout revision is not evidence for an isolated gameplay draft or UE project.'
      };
      writeFileSync(join(evidenceDir, 'evidence.json'), JSON.stringify(evidence, null, 2));
      console.error(`BLOCKED/INCOMPLETE: ${result.prerequisiteBlockers.join('; ')}`);
      process.exitCode = 3;
      return;
    }
    const evidence = {
      status: 'PRECHECK_ONLY',
      verdict: 'NOT ACCEPTANCE',
      blockers: ['Runtime acceptance was not executed'],
      startedAt: new Date().toISOString(),
      manifestPath,
      manifestHash: manifestHash(manifest),
      mainCheckoutRevision: gitRevision(repositoryRoot),
      projectUnderTest: 'NOT ESTABLISHED',
      projectUnderTestRevision: null,
      revisionCaveat: 'The main checkout revision is not evidence for an isolated gameplay draft or UE project.'
    };
    writeFileSync(join(evidenceDir, 'evidence.json'), JSON.stringify(evidence, null, 2));
    console.log(`PRECHECK_ONLY: no multiplayer acceptance result was executed`);
    process.exitCode = 0;
    return;
  }

  if (!result.ok) {
    const evidence = {
      status: 'BLOCKED',
      verdict: 'INCOMPLETE',
      blockers: result.blockers,
      startedAt: new Date().toISOString(),
      manifestPath,
      manifestHash: manifestHash(manifest),
      mainCheckoutRevision: gitRevision(repositoryRoot),
      projectUnderTestRevision: null,
      projectUnderTest: 'NOT ESTABLISHED',
      engineRevision: null,
      revisionCaveat: 'The main checkout revision is not evidence for an isolated gameplay draft or UE project.'
    };
    writeFileSync(join(evidenceDir, 'evidence.json'), JSON.stringify(evidence, null, 2));
    console.error(`BLOCKED/INCOMPLETE: ${result.blockers.join('; ')}`);
    process.exitCode = 3;
    return;
  }

}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main().catch(error => {
    const evidenceDir = makeEvidenceDirectory();
    writeFileSync(join(evidenceDir, 'evidence.json'), JSON.stringify({
      status: 'BLOCKED',
      verdict: 'INCOMPLETE',
      reason: `unexpected harness error: ${error.message}`
    }, null, 2));
    console.error(`BLOCKED/INCOMPLETE: unexpected harness error: ${error.message}`);
    process.exitCode = 3;
  });
}
