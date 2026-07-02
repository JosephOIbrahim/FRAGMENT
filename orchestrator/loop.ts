// loop.ts — the deterministic outer harness, v2.
//
// Derived from one axiom: agent claims are untrusted; only deterministic
// evidence transitions state. Consequences visible in this file:
//   - JUDGMENT IS SCRIPT-OWNED. The orchestrator runs the trusted check itself
//     and gates on the exit code. No LLM score is parsed anywhere. (v1's
//     scored Evaluator + JSON gate are deleted.)
//   - LLMs fill exactly three roles: Generator (writes code), Diagnostician
//     (translates failure evidence into a ticket — runs only on failure),
//     Scribe (distills memory — runs only on success).
//   - TICKET-FILE INTERFACE. The Diagnostician writes the ticket file directly;
//     the orchestrator never parses agent output. If the Diagnostician fails,
//     the evidence-built skeleton ticket stands. Zero parse fragility.
//   - RESUMABLE. state.json is written atomically after every transition.
//     Kill it any time; rerun; it continues. Delete state.json to restart.
//   - Features branch FROM integration, so m3 contains merged m2. Merges run
//     inside a dedicated _integration worktree — the orchestrator's own
//     checkout is never mutated.
//
// Run:  ANTHROPIC_API_KEY=... npx tsx orchestrator/loop.ts
// Keyless self-test of the machinery: npm run smoke

import { query } from "@anthropic-ai/claude-agent-sdk";
import { readFileSync, writeFileSync, existsSync, mkdirSync } from "node:fs";
import { execSync } from "node:child_process";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";
import { CONFIG, Milestone } from "./config.js";
import { loadState, saveState, HarnessState, Outcome } from "./state.js";
import { runChecks, renderSkeletonTicket, restoreTrustedVerify } from "./verify.js";

const ROOT = join(dirname(fileURLToPath(import.meta.url)), "..");
const STATE_PATH = join(ROOT, ".claude", "state.json");
const sys = (name: string) => readFileSync(join(ROOT, "agents", `${name}.md`), "utf8");

// ---------------------------------------------------------------- agent runs
// Stable systemPrompt first, variable task last: maximizes prompt-cache hits.
// No `resume` anywhere — every session is a fresh context, by design.
async function runAgent(role: keyof typeof CONFIG.models, prompt: string, cwd: string): Promise<void> {
  for await (const msg of query({
    prompt,
    options: {
      model: CONFIG.models[role],
      systemPrompt: sys(role),
      cwd,
      allowedTools: CONFIG.tools[role],
      settingSources: ["project"],
      permissionMode: "acceptEdits",
    },
  } as any)) {
    const m = msg as any;
    if (m.type === "result") {
      if (m.subtype === "success") return;
      console.error(`[${role}] agent ended WITHOUT success: ${m.subtype} ${m.result ?? m.error ?? ""}`);
      return;
    }
  }
  console.error(`[${role}] agent stream closed with no result message`);
}

// ------------------------------------------------------------------ git bits
function git(args: string, cwd: string): string {
  return execSync(`git ${args}`, { cwd, encoding: "utf8" }).trim();
}

function assertRepo(): void {
  try { git("rev-parse --is-inside-work-tree", ROOT); }
  catch {
    console.error("Not a git repo. Run: git init && git add -A && git commit -m 'harness v2'");
    process.exit(1);
  }
}

function ensureIntegration(): string {
  try { git("rev-parse --verify integration", ROOT); }
  catch { git("branch integration", ROOT); }
  const wt = join(ROOT, ".claude", "worktrees", "_integration");
  if (!existsSync(wt)) git(`worktree add "${wt}" integration`, ROOT);
  return wt;
}

// Every feature branches from integration so the dependency chain is real:
// m3's worktree contains merged m2. (v1 branched from stale root HEAD — bug.)
function makeWorktree(feature: string): string {
  const wt = join(ROOT, ".claude", "worktrees", feature);
  if (!existsSync(wt)) {
    try { git(`worktree add -b feat/${feature} "${wt}" integration`, ROOT); }
    catch { git(`worktree add "${wt}" feat/${feature}`, ROOT); } // branch exists from a prior run
  }
  return wt;
}

function mergeFeature(feature: string, integrationWt: string): string {
  git(`merge --no-ff feat/${feature} -m "merge ${feature} (check PASS)"`, integrationWt);
  return git("rev-parse HEAD", integrationWt);
}

// -------------------------------------------------------------- ticket & log
function writeTicket(wt: string, content: string): string {
  const p = join(wt, ".claude", "rules", "remediation_ticket.md");
  mkdirSync(dirname(p), { recursive: true });
  writeFileSync(p, content);
  return p;
}

function logOutcome(id: string, round: number, o: Outcome): void {
  const brief = o.kind === "fail" ? `fail@${o.stage}` : o.kind;
  console.log(`[${id}] round ${round}: ${brief}`);
}

// -------------------------------------------------------------- per-milestone
async function buildMilestone(m: Milestone, state: HarnessState, integrationWt: string): Promise<"merged" | "halted" | "env_wedged"> {
  const ms = state.milestones[m.id];
  const wt = makeWorktree(m.id);

  for (; ms.round <= CONFIG.maxRounds; ms.round++) {
    saveState(STATE_PATH, state);
    console.log(`\n=== ${m.id} · round ${ms.round}/${CONFIG.maxRounds} ===`);

    // Generator starts from a pristine exam too — no stale tampering lingers.
    restoreTrustedVerify(ROOT, wt);
    ms.status = "building"; saveState(STATE_PATH, state);

    const ticketPath = join(wt, ".claude", "rules", "remediation_ticket.md");
    const repair = ms.round > 1 && existsSync(ticketPath);
    const task = repair
      ? `REPAIR MODE.\nRead .claude/rules/remediation_ticket.md and fix ONLY the listed failure. No unrelated refactors. ` +
        `Run \`bash ${m.check} $RANDOM\` locally until it passes, then make ONE atomic commit and update claude-progress.md.`
      : `BUILD MODE.\nImplement exactly one milestone: "${m.id}".\n${m.desc}\n` +
        `Read CLAUDE.md and specs/build-spec.md §${m.id} first — the spec's acceptance criteria ARE the check. ` +
        `Build, run \`bash ${m.check} $RANDOM\` locally until green, make ONE atomic commit, update claude-progress.md.`;

    await runAgent("generator", task, wt);

    // JUDGMENT: trusted script, fresh nonce, hard timeout. Nothing else counts.
    const outcome = runChecks(ROOT, wt, m.check, m.timeoutMs);
    ms.lastOutcome = outcome; saveState(STATE_PATH, state);
    logOutcome(m.id, ms.round, outcome);

    if (outcome.kind === "env_wedged") {
      console.error(`\n◆ ENVIRONMENT WEDGED: ${outcome.reason}\nHalting the run — reboot/driver reset, then rerun to resume from here.`);
      return "env_wedged";
    }

    if (outcome.kind === "pass") {
      await runAgent("scribe",
        `Milestone "${m.id}" just passed its trusted check. Distill durable lessons into DECISIONS.md (dated append) ` +
        `and prune CLAUDE.md to stay under ~2500 tokens without deleting any invariant. Commit nothing else.`, wt);
      // Scribe edits are part of the feature branch; commit them if left uncommitted.
      try { git(`add -A`, wt); git(`commit -m "scribe: distill ${m.id}" --allow-empty`, wt); } catch { /* fine */ }
      ms.mergedSha = mergeFeature(m.id, integrationWt);
      ms.status = "merged"; saveState(STATE_PATH, state);
      return "merged";
    }

    if (outcome.kind === "fail" && outcome.stage === "check-not-authored") {
      console.error(`\n◆ CHECK NOT AUTHORED for ${m.id}. Author ${m.check} per specs/build-spec.md §${m.id}, then rerun. ` +
        `(This is the human's job in this system: writing exams, not reviewing code.)`);
      ms.status = "halted"; saveState(STATE_PATH, state);
      return "halted";
    }

    // FAIL / CRASH / TIMEOUT → skeleton ticket from evidence, Diagnostician enriches.
    writeTicket(wt, renderSkeletonTicket(m.id, ms.round + 1, outcome));
    await runAgent("diagnostician",
      `The trusted check for "${m.id}" did not pass. A skeleton ticket with raw evidence is at ` +
      `.claude/rules/remediation_ticket.md. Read it, read verify/evidence.json if present, read the relevant logs and the ` +
      `git diff, then REWRITE that ticket file with a root-cause diagnosis and a minimal, file-targeted fix list. ` +
      `You write ONLY that file.`, wt);
  }

  ms.status = "halted"; saveState(STATE_PATH, state);
  return "halted";
}

// ------------------------------------------------------------------------ main
async function main() {
  if (!process.env.ANTHROPIC_API_KEY) { console.error("Set ANTHROPIC_API_KEY."); process.exit(1); }
  assertRepo();
  const integrationWt = ensureIntegration();
  const state = loadState(STATE_PATH, CONFIG.milestones.map((m) => m.id));

  for (const m of CONFIG.milestones) {
    const ms = state.milestones[m.id];
    if (ms.status === "merged") { console.log(`[${m.id}] already merged — skipping (resume)`); continue; }

    const result = await buildMilestone(m, state, integrationWt);
    if (result === "merged") continue;

    if (result === "env_wedged") process.exit(3);
    if (m.gate) {
      console.error(`\n◆ FEASIBILITY GATE ${m.id} FAILED after ${CONFIG.maxRounds} rounds. Stopping the swarm by design — ` +
        `resolve the unknown (or revise the integration strategy) before any downstream work.`);
    } else {
      console.error(`\nStopping: ${m.id} unresolved after ${CONFIG.maxRounds} rounds. Review the last ticket in its worktree.`);
    }
    process.exit(2);
  }
  console.log("\nAll autonomous milestones (M1–M7) merged to integration. M8 — the aesthetics, the volatility slider — is yours.");
}

main().catch((e) => { console.error(e); process.exit(1); });
