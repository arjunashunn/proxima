import {
  QUEST_SCHEMA_VERSION,
  assertQuestId,
  assertQuestInteger,
  assertQuestSchemaVersion,
  clone,
  deepFreeze,
} from './common.js';

const EVIDENCE_KEYS = new Set(['sourceEventId', 'contributionId']);
const PERSISTENCE_RULES = new Set(['immediate', 'extract']);

function assertUniqueIds(values, label, getId) {
  const seen = new Set();
  for (const value of values) {
    const id = assertQuestId(getId(value), label);
    if (seen.has(id)) throw new TypeError(`Duplicate ${label}: ${id}`);
    seen.add(id);
  }
}

function assertGroups(groups, label, allowedIds) {
  if (!Array.isArray(groups) || groups.length === 0) throw new TypeError(`${label} must contain at least one group`);
  for (const [index, group] of groups.entries()) {
    if (!Array.isArray(group) || group.length === 0) throw new TypeError(`${label}[${index}] must be non-empty`);
    const seen = new Set();
    for (const id of group) {
      assertQuestId(id, `${label} reference`);
      if (!allowedIds.has(id)) throw new TypeError(`${label} references unknown id: ${id}`);
      if (seen.has(id)) throw new TypeError(`${label} contains duplicate id: ${id}`);
      seen.add(id);
    }
  }
}

function assertAcyclic(nodes, edges, label) {
  const visiting = new Set();
  const visited = new Set();
  function visit(id) {
    if (visiting.has(id)) throw new TypeError(`${label} contains a cycle at ${id}`);
    if (visited.has(id)) return;
    visiting.add(id);
    for (const next of edges(id)) visit(next);
    visiting.delete(id);
    visited.add(id);
  }
  for (const id of nodes) visit(id);
}

function normalizeProject(project) {
  assertQuestId(project.projectId, 'projectId');
  assertQuestInteger(project.version, 'project version');
  if (!Array.isArray(project.prerequisiteProjectIds)) throw new TypeError('prerequisiteProjectIds must be an array');
  if (!Array.isArray(project.requiredGoalGroups)) throw new TypeError('requiredGoalGroups must be an array');
  return project;
}

function normalizeGoal(goal) {
  assertQuestId(goal.goalId, 'goalId');
  assertQuestId(goal.projectId, 'goal projectId');
  assertQuestInteger(goal.version, 'goal version');
  if (!Array.isArray(goal.prerequisiteGoalIds)) throw new TypeError('prerequisiteGoalIds must be an array');
  if (!Array.isArray(goal.objectives) || goal.objectives.length === 0) {
    throw new TypeError(`Goal ${goal.goalId} must define finite objectives`);
  }
  if (!Array.isArray(goal.completionGroups)) throw new TypeError('completionGroups must be an array');
  assertUniqueIds(goal.objectives, `objectiveId in ${goal.goalId}`, objective => objective.objectiveId);
  for (const objective of goal.objectives) {
    assertQuestId(objective.objectiveId, 'objectiveId');
    assertQuestInteger(objective.requiredCount, 'objective requiredCount');
    if (!Array.isArray(objective.eventTypes) || objective.eventTypes.length === 0) {
      throw new TypeError(`Objective ${objective.objectiveId} must allow at least one event type`);
    }
    for (const eventType of objective.eventTypes) assertQuestId(eventType, 'eventType');
    if (!PERSISTENCE_RULES.has(objective.persistenceRule)) {
      throw new TypeError(`Objective ${objective.objectiveId} has unsupported persistenceRule`);
    }
    if (!EVIDENCE_KEYS.has(objective.uniqueBy)) {
      throw new TypeError(`Objective ${objective.objectiveId} has unsupported uniqueBy`);
    }
    if (objective.evidenceSharingGroup !== undefined) {
      assertQuestId(objective.evidenceSharingGroup, 'evidenceSharingGroup');
    }
  }
  assertGroups(goal.completionGroups, `completionGroups for ${goal.goalId}`, new Set(goal.objectives.map(objective => objective.objectiveId)));
  if (goal.titleKey !== undefined) assertQuestId(goal.titleKey, 'titleKey');
  if (goal.entitlementRefs !== undefined) {
    if (!Array.isArray(goal.entitlementRefs)) throw new TypeError('entitlementRefs must be an array');
    for (const reference of goal.entitlementRefs) assertQuestId(reference, 'entitlementRef');
    if (new Set(goal.entitlementRefs).size !== goal.entitlementRefs.length) {
      throw new TypeError(`Goal ${goal.goalId} contains duplicate entitlementRefs`);
    }
  }
  return goal;
}

export function createQuestCatalog({ schemaVersion = QUEST_SCHEMA_VERSION, projects, goals } = {}) {
  assertQuestSchemaVersion(schemaVersion);
  if (!Array.isArray(projects) || !Array.isArray(goals)) {
    throw new TypeError('Quest catalog requires projects and goals arrays');
  }
  assertUniqueIds(projects, 'projectId', project => project.projectId);
  assertUniqueIds(goals, 'goalId', goal => goal.goalId);
  projects.forEach(normalizeProject);
  goals.forEach(normalizeGoal);

  const projectIds = new Set(projects.map(project => project.projectId));
  const goalIds = new Set(goals.map(goal => goal.goalId));
  for (const project of projects) {
    for (const prerequisite of project.prerequisiteProjectIds) {
      assertQuestId(prerequisite, 'prerequisiteProjectId');
      if (!projectIds.has(prerequisite)) throw new TypeError(`Unknown prerequisite project: ${prerequisite}`);
    }
    assertGroups(project.requiredGoalGroups, `requiredGoalGroups for ${project.projectId}`, goalIds);
    for (const goalId of project.requiredGoalGroups.flat()) {
      if (goals.find(goal => goal.goalId === goalId)?.projectId !== project.projectId) {
        throw new TypeError(`Project ${project.projectId} requires a goal owned by another project: ${goalId}`);
      }
    }
  }
  for (const goal of goals) {
    if (!projectIds.has(goal.projectId)) throw new TypeError(`Unknown project for goal ${goal.goalId}`);
    for (const prerequisite of goal.prerequisiteGoalIds) {
      assertQuestId(prerequisite, 'prerequisiteGoalId');
      if (!goalIds.has(prerequisite)) throw new TypeError(`Unknown prerequisite goal: ${prerequisite}`);
      if (prerequisite === goal.goalId) throw new TypeError(`Goal ${goal.goalId} cannot depend on itself`);
    }
  }

  assertAcyclic(projects.map(project => project.projectId),
    id => projects.find(project => project.projectId === id).prerequisiteProjectIds,
    'Project prerequisites');
  assertAcyclic(goals.map(goal => goal.goalId),
    id => goals.find(goal => goal.goalId === id).prerequisiteGoalIds,
    'Goal prerequisites');
  const projectNodes = projects.map(project => `project:${project.projectId}`);
  const goalNodes = goals.map(goal => `goal:${goal.goalId}`);
  const allNodes = [...projectNodes, ...goalNodes];
  const dependencies = new Map();
  for (const project of projects) {
    dependencies.set(`project:${project.projectId}`, [
      ...project.prerequisiteProjectIds.map(id => `project:${id}`),
      ...project.requiredGoalGroups.flat().map(id => `goal:${id}`),
    ]);
  }
  for (const goal of goals) {
    dependencies.set(`goal:${goal.goalId}`, [
      ...goal.prerequisiteGoalIds.map(id => `goal:${id}`),
      ...projects.find(project => project.projectId === goal.projectId).prerequisiteProjectIds.map(id => `project:${id}`),
    ]);
  }
  assertAcyclic(allNodes, id => dependencies.get(id), 'Combined project and goal prerequisites');

  const projectMap = Object.fromEntries(projects.map(project => [project.projectId, clone(project)]));
  const goalMap = Object.fromEntries(goals.map(goal => [goal.goalId, clone(goal)]));
  return deepFreeze({ schemaVersion, projects: projectMap, goals: goalMap });
}
