"""Contract/example validation, not a physical simulator or complete rules referee."""
from pathlib import Path
import copy
import hashlib
import importlib.metadata
import json
import math
import sys

ROOT = Path(__file__).resolve().parent
from jsonschema import Draft202012Validator, FormatChecker

schema = json.loads((ROOT / "protocol.schema.json").read_text(encoding="utf-8"))
Draft202012Validator.check_schema(schema)
validator = Draft202012Validator(schema, format_checker=FormatChecker())

def load(name):
    return json.loads((ROOT / name).read_text(encoding="utf-8"))

def require(condition, message):
    if not condition:
        raise ValueError(message)

def wire(item):
    validator.validate(item)
    def finite(value):
        if isinstance(value, float):
            require(math.isfinite(value), "non-finite number")
        elif isinstance(value, list):
            for part in value: finite(part)
        elif isinstance(value, dict):
            for part in value.values(): finite(part)
    finite(item)

def canonical(value):
    return json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":"), allow_nan=False).encode("utf-8")

def unique(items, key):
    values = [x[key] for x in items]
    require(len(set(values)) == len(values), f"duplicate {key}")

def check_session(message):
    wire(message)
    body = message["payload"]
    unique(body["ball_catalogue"], "ball_id")
    unique(body["assets"], "asset_id")
    require(body["player_id"] in body["players"], "unknown player")
    require(sorted(a["kind"] for a in body["assets"]) == ["actuator", "physics", "rules", "table"], "asset kinds")
    for asset in body["assets"]:
        require(hashlib.sha256(canonical(asset["content"])).hexdigest() == asset["sha256"], "asset digest mismatch")

def check_ball_set(balls, session):
    catalogue = {b["ball_id"]: b for b in session["payload"]["ball_catalogue"]}
    unique(balls, "ball_id")
    require({b["ball_id"] for b in balls} == set(catalogue), "ball snapshot is not complete")
    for ball in balls:
        if ball["location"] == "on_table" and ball["position_m"]["status"] == "known":
            require(ball["position_m"]["value"][2] >= catalogue[ball["ball_id"]]["radius_m"] - 1e-9,
                    "on-table ball centre below cloth")

def check_observation(message, session):
    wire(message)
    p = message["payload"]
    require(message["session_id"] == session["session_id"], "wrong session")
    check_ball_set(p["balls"], session)
    require(p["rule_state"]["game"] == session["payload"]["game"], "game mismatch")
    require(set(p["match"]["scores"]) == set(session["payload"]["players"]), "score owner mismatch")
    unique(p["legal"]["contexts"], "context_id")
    unique(p["options"], "option_id")
    if p["allowed_actions"]:
        require(p["decision_id"] is not None and p["actor_id"] in session["payload"]["players"], "missing active decision")
    if "stroke" in p["allowed_actions"]:
        require(p["phase"] == "awaiting_stroke", "stroke offered in wrong phase")
        require(p["legal"]["status"] == "ready" and p["legal"]["contexts"], "stroke without ready context")
        require(not any(t["blocks_stroke"] for t in p["pending_tasks"]), "stroke blocked by pending task")
        require(all(b["position_m"]["status"] == "known" for b in p["balls"] if b["location"] == "on_table"),
                "fixture's complete-view stroke cannot have an unknown on-table position")
    if "choose" in p["allowed_actions"]:
        require(p["phase"] == "awaiting_choice" and p["options"], "choice without offered options")
    if p["phase"] in {"resolving", "awaiting_ruling", "awaiting_respot", "paused", "finished", "reconciling"}:
        require(not p["allowed_actions"], "blocked phase offered an action")
    catalogue = {b["ball_id"] for b in session["payload"]["ball_catalogue"]}
    permissions = {v["permission_id"] for v in p["legal"]["placement_permissions"]}
    for ctx in p["legal"]["contexts"]:
        unique(ctx["ball_roles"], "ball_id")
        require(set(ctx["first_contact"]["allowed_ball_ids"]) <= catalogue, "unknown first-contact ball")
        require({b["ball_id"] for b in ctx["ball_roles"]} <= catalogue, "unknown ball role")
        if ctx["first_contact"]["requirement"] == "required":
            require(bool(ctx["first_contact"]["allowed_ball_ids"]), "required contact has empty target set")
        require(ctx["placement_permission_id"] is None or ctx["placement_permission_id"] in permissions,
                "unresolved placement permission")

def check_command(message, observation, session):
    wire(message)
    require(message["session_id"] == session["session_id"], "wrong command session")
    p, observed = message["payload"], observation["payload"]
    require(p["expected_state_rev"] == observed["state_rev"], "STALE_REVISION")
    require(p["decision_id"] == observed["decision_id"], "WRONG_DECISION")
    require(p["actor_id"] == observed["actor_id"] == session["payload"]["player_id"], "NOT_YOUR_TURN")
    action = p["action"]
    require(action["kind"] in observed["allowed_actions"], "WRONG_PHASE")
    if action["kind"] in {"choose", "concede"}:
        require(action["option_id"] in {o["option_id"] for o in observed["options"]}, "INVALID_OPTION")
        return
    require(observed["phase"] == "awaiting_stroke" and observed["legal"]["status"] == "ready", "not ready")
    require(not any(t["blocks_stroke"] for t in observed["pending_tasks"]), "pending task")
    contexts = {c["context_id"]: c for c in observed["legal"]["contexts"]}
    require(action["context_id"] in contexts, "INVALID_CONTEXT")
    ctx = contexts[action["context_id"]]
    actuator = next(a["content"] for a in session["payload"]["assets"] if a["kind"] == "actuator")
    cue_defs = {cue["cue_id"]: cue for cue in actuator["cues"]}
    cue = action["cue"]
    require(cue["cue_id"] in cue_defs, "unknown cue")
    limits = cue_defs[cue["cue_id"]]
    require(limits["speed_range_mps"][0] <= cue["speed_mps"] <= limits["speed_range_mps"][1], "speed limit")
    require(limits["elevation_range_rad"][0] <= cue["elevation_rad"] <= limits["elevation_range_rad"][1], "elevation limit")
    require(cue["tip"]["u"]**2 + cue["tip"]["v"]**2 <= limits["tip_radius_max"]**2 + 1e-12, "tip outside radial limit")
    permission_id = ctx["placement_permission_id"]
    if permission_id is None:
        require("placement" not in action, "placement without permission")
    else:
        permission = next(x for x in observed["legal"]["placement_permissions"] if x["permission_id"] == permission_id)
        if permission["must_place"]: require("placement" in action, "required placement missing")
        if "placement" in action:
            require(action["placement"]["permission_id"] == permission_id, "wrong placement permission")
            # Full domain, sphere overlap and cue access require the advertised model implementation.
    call = ctx["called_shot"]
    if call["policy"] == "none":
        require("called_shot" not in action, "formal call not part of this context")
    else:
        require("called_shot" in action, "required call missing")
        require(action["called_shot"]["ball_id"] in call["eligible_ball_ids"], "invalid called ball")

def check_report(report, command, next_observation, session):
    wire(report)
    p = report["payload"]
    require(p["action_id"] == command["payload"]["action_id"], "report action mismatch")
    require(p["pre_state_rev"] == command["payload"]["expected_state_rev"], "report revision mismatch")
    require(p["post_state_rev"] > p["pre_state_rev"], "non-monotonic revision")
    require(p["post_state_rev"] == next_observation["payload"]["state_rev"], "next revision mismatch")
    require(p["next_observation_id"] == next_observation["message_id"], "wrong next observation")
    check_ball_set(p["physical_end_balls"], session)
    unique(p["events"], "event_id")
    events = {e["event_id"]: e for e in p["events"]}
    done, visiting = set(), set()
    def visit(event_id):
        require(event_id in events, "unresolved event predecessor")
        require(event_id not in visiting, "cyclic event order")
        if event_id in done: return
        visiting.add(event_id)
        event = events[event_id]
        lo, hi = event["time_interval_s"]
        require(lo <= hi, "reversed event interval")
        for parent in event["after_event_ids"]: visit(parent)
        visiting.remove(event_id)
        done.add(event_id)
    for event_id in events: visit(event_id)
    for foul in p["ruling"]["fouls"]:
        require(set(foul["evidence_event_ids"]) <= set(events), "unresolved foul evidence")
    if p["ruling"]["status"] == "pending":
        require(p["ruling"]["outcome"] == "pending", "pending ruling advertised final outcome")
        require("stroke" not in next_observation["payload"]["allowed_actions"], "pending ruling permits next stroke")

class Ledger:
    """Only demonstrates logical deduplication order; not a physical execution guarantee."""
    def __init__(self):
        self.seen = {}
        self.closed_decisions = set()
        self.accept_count = 0
    def accept(self, command, observation, session):
        wire(command)
        body = command["payload"]
        key = (command["session_id"], body["action_id"])
        digest = hashlib.sha256(canonical(body)).hexdigest()
        if key in self.seen:
            require(self.seen[key] == digest, "IDEMPOTENCY_CONFLICT")
            return "replayed"
        decision_key = (command["session_id"], body["decision_id"])
        require(decision_key not in self.closed_decisions, "decision already consumed")
        check_command(command, observation, session)
        self.seen[key] = digest
        self.closed_decisions.add(decision_key)
        self.accept_count += 1
        return "accepted"

session = load("examples.session.json")
observation = load("examples.observation.json")
command = load("examples.command.json")
exchange = load("examples.exchange.json")
choice, choice_command = load("examples.choice.json")
games = load("examples.game_states.json")
check_session(session)
for message in exchange + [choice, choice_command]: wire(message)
for observed in [observation, exchange[5], choice]: check_observation(observed, session)
check_command(command, observation, session)
check_command(choice_command, choice, session)
require(exchange[3]["payload"]["command_message_id"] == command["message_id"], "receipt request mismatch")
check_report(exchange[4], command, exchange[5], session)
for game, definition in [("chinese_eight", "eight_state"), ("snooker", "snooker_state")]:
    Draft202012Validator({"$ref": f"#/$defs/{definition}", "$defs": schema["$defs"]}).validate(games[game])

failures_checked = []
def rejects(name, fn):
    try: fn()
    except Exception: failures_checked.append(name)
    else: raise AssertionError(f"Negative case unexpectedly accepted: {name}")

bad = copy.deepcopy(command); bad["payload"]["expected_state_rev"] = 41
rejects("stale revision", lambda: check_command(bad, observation, session))
bad = copy.deepcopy(command); bad["payload"]["action"]["cue"]["tip"] = {"u": .8, "v": .8}
rejects("tip circle, not per-axis square", lambda: check_command(bad, observation, session))
bad = copy.deepcopy(command); bad["payload"]["action"]["cue"]["speed_mps"] = 20
rejects("actuator speed range", lambda: check_command(bad, observation, session))
bad = copy.deepcopy(command); bad["payload"]["action"]["cue"]["azimuth_rad"] = 90
rejects("degrees passed as radians", lambda: wire(bad))
bad = copy.deepcopy(command); bad["payload"]["action"]["context_id"] = "ctx-expired"
rejects("context from different revision", lambda: check_command(bad, observation, session))
bad = copy.deepcopy(command); bad["payload"]["actor_id"] = "p2"
rejects("wrong player", lambda: check_command(bad, observation, session))
bad = copy.deepcopy(command); bad["payload"]["action"]["placement"] = {"permission_id": "none", "position_m": [0,0,0]}
rejects("ungranted placement", lambda: check_command(bad, observation, session))
bad = copy.deepcopy(choice_command); bad["payload"]["action"]["option_id"] = "old-option"
rejects("expired choice", lambda: check_command(bad, choice, session))
bad = copy.deepcopy(choice_command); bad["payload"]["action"]["cue"] = command["payload"]["action"]["cue"]
rejects("choice cannot smuggle a stroke", lambda: wire(bad))
bad = copy.deepcopy(observation); bad["payload"]["balls"].pop()
rejects("off-table ball omitted", lambda: check_observation(bad, session))
bad = copy.deepcopy(observation); bad["payload"]["balls"][1] = copy.deepcopy(bad["payload"]["balls"][0])
rejects("duplicate ball identity", lambda: check_observation(bad, session))
bad = copy.deepcopy(observation); bad["payload"]["balls"][0]["position_m"] = {"status": "unknown", "reason": "occluded"}
rejects("unknown layout advertised executable", lambda: check_observation(bad, session))
bad = copy.deepcopy(observation); bad["payload"]["pending_tasks"] = [{"task_id":"spot-1","kind":"respot","actor_id":"environment","blocks_stroke":True}]
rejects("respot not finished", lambda: check_observation(bad, session))
bad = copy.deepcopy(observation); bad["payload"]["phase"] = "awaiting_ruling"
rejects("ruling pending but stroke offered", lambda: check_observation(bad, session))
bad = copy.deepcopy(exchange[4]); bad["payload"]["events"][0]["after_event_ids"] = ["e3"]
rejects("cyclic event order", lambda: check_report(bad, command, exchange[5], session))
bad = copy.deepcopy(exchange[4]); bad["payload"]["events"][0]["time_interval_s"] = [.3,.2]
rejects("invalid event uncertainty interval", lambda: check_report(bad, command, exchange[5], session))
bad = copy.deepcopy(exchange[4]); bad["payload"]["ruling"]["status"] = "pending"; bad["payload"]["ruling"]["outcome"] = "pending"
rejects("pending decision permits another stroke", lambda: check_report(bad, command, exchange[5], session))
bad = copy.deepcopy(session); bad["payload"]["assets"][0]["content"]["authority"] = "changed"
rejects("asset changed without digest update", lambda: check_session(bad))
bad = copy.deepcopy(exchange[3]); bad["payload"]["status"] = "rejected"
rejects("rejection without error", lambda: wire(bad))
ledger = Ledger()
require(ledger.accept(command, observation, session) == "accepted", "first submission")
retransmission = copy.deepcopy(command); retransmission["message_id"] = "m-retransmitted"
require(ledger.accept(retransmission, exchange[5], session) == "replayed", "retry must precede stale revision rejection")
require(ledger.accept_count == 1, "duplicate logical execution")
bad = copy.deepcopy(command); bad["payload"]["action_id"] = "action-new-id-same-decision"
rejects("new action ID cannot reuse consumed decision", lambda: ledger.accept(bad, observation, session))
bad = copy.deepcopy(command); bad["payload"]["action"]["cue"]["speed_mps"] = 2
rejects("same action ID, changed payload", lambda: ledger.accept(bad, exchange[5], session))
require(ledger.accept(retransmission, exchange[5], session) == "replayed", "conflict must preserve original action")
require(ledger.accept_count == 1, "conflict changed original action state")

result = {"schema": "Draft 2020-12", "schema_well_formed": True,
          "example_message_count": len(exchange) + 2, "game_extension_count": len(games),
          "negative_cases_rejected": len(failures_checked), "negative_cases": failures_checked,
          "idempotent_retry_execution_count": ledger.accept_count,
          "jsonschema_version": importlib.metadata.version("jsonschema"),
          "scope": "Structure and selected protocol invariants only; not complete game/physics validation."}
(ROOT / "VALIDATION.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
print(json.dumps(result, ensure_ascii=False, indent=2))
