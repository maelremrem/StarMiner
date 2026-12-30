"""Opt-in ntfy alerts for the StarMiner bridge."""
import json
import math
import re
import urllib.request
from urllib.parse import urlsplit

RULES = {
    "asic_temp": ("temp", "NTFY_ASIC_TEMP", 65, 3, "°C", 4, "thermometer", "Température ASIC élevée", "High ASIC temperature"),
    "vr_temp": ("vrTemp", "NTFY_VR_TEMP", 85, 3, "°C", 4, "thermometer", "Température VRM élevée", "High VRM temperature"),
    "errors": ("errorPercentage", "NTFY_ERROR_PERCENT", 2, 0.5, "%", 4, "warning", "Taux d’erreurs ASIC élevé", "High ASIC error rate"),
    "low_hashrate": ("hash_ratio", "NTFY_HASHRATE_PERCENT", 75, 5, "%", 4, "chart_with_downwards_trend", "Hashrate faible", "Low hashrate"),
    "power": ("power", "NTFY_POWER_W", 27, 1, "W", 4, "zap", "Consommation élevée", "High power consumption"),
}
FLAGS = {
    "fan": (1, "Ventilation insuffisante", "Low fan speed", "warning"),
    "supply": (2, "Alimentation instable", "Unstable power supply", "zap"),
    "sensor": (16, "Sonde invalide", "Invalid sensor", "warning"),
}
EVENTS = {
    "block_found": (5, "tada,bitcoin", "Bloc candidat trouvé !", "Block candidate found!"),
    "new_record": (3, "trophy", "Nouveau record de difficulté", "New difficulty record"),
    "pool_changed": (3, "arrows_counterclockwise", "Changement de pool", "Pool changed"),
    "update": (3, "package", "Dernière version publiée", "Latest release"),
}
DEFAULT_EVENTS = "asic_temp,vr_temp,errors,low_hashrate,fan,supply,sensor,fault,recovery,pool_unavailable,offline,block_found,resolved"
ALL_EVENTS = set(RULES) | set(FLAGS) | set(EVENTS) | {"fault", "recovery", "pool_unavailable", "offline", "resolved"}
MAX_PENDING = 512


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def number(value):
    try:
        n = float(value)
        return n if math.isfinite(n) else None
    except (ValueError, TypeError):
        return None


class Ntfy:
    def __init__(self, env, device):
        self.device = device
        self.topic = env("NTFY_TOPIC", "")
        self.url = env("NTFY_URL", "https://ntfy.sh").rstrip("/") + "/"
        self.token = env("NTFY_TOKEN", "")
        self.enabled = bool(self.topic)
        self.fr = env("NTFY_LANGUAGE", "en") == "fr"
        self.events = set()
        self.delay = 60
        self.thresholds = {}
        if not self.enabled:
            return
        dest = urlsplit(self.url)
        if (dest.scheme not in ("http", "https") or not dest.hostname or dest.username or dest.password
                or dest.query or dest.fragment or not re.fullmatch(r"[A-Za-z0-9_-]{1,64}", self.topic)):
            raise ValueError("Invalid ntfy server or topic")
        if dest.scheme != "https" and (self.token or env("NTFY_ALLOW_HTTP") != "1"):
            raise ValueError("ntfy requires HTTPS; opt in for unauthenticated LAN HTTP")
        if any(c in self.token for c in "\r\n"):
            raise ValueError("Invalid ntfy token")
        self.events = {x.strip() for x in env("NTFY_EVENTS", DEFAULT_EVENTS).split(",") if x.strip()}
        if self.events - ALL_EVENTS:
            raise ValueError("Unknown ntfy event")
        self.delay = int(env("NTFY_DURATION_SECONDS", "60"))
        if not 10 <= self.delay <= 3600:
            raise ValueError("Invalid ntfy duration")
        bounds = {"asic_temp": (30, 95), "vr_temp": (40, 120), "errors": (0.5, 100),
                  "low_hashrate": (10, 95), "power": (5, 100)}
        for rule, (_, setting, default, *_) in RULES.items():
            n = number(env(setting, str(default)))
            lo, hi = bounds[rule]
            if n is None or not lo <= n <= hi:
                raise ValueError("Invalid " + setting)
            self.thresholds[rule] = n

    def init(self, db):
        db.executescript("""
            CREATE TABLE IF NOT EXISTS ntfy_states(
                rule TEXT PRIMARY KEY, active INTEGER, since INTEGER, last INTEGER, boot TEXT);
            CREATE TABLE IF NOT EXISTS ntfy_queue(
                id INTEGER PRIMARY KEY AUTOINCREMENT, rule TEXT, t INTEGER, priority INTEGER,
                payload TEXT, attempts INTEGER DEFAULT 0, retry INTEGER DEFAULT 0);
        """)

    def push(self, db, rule, now, priority, tags, title, message):
        if not self.enabled or rule not in self.events:
            return
        payload = dict(title=f"{self.device} · {title}", message=message, priority=priority, tags=tags.split(","))
        db.execute("INSERT INTO ntfy_queue(rule,t,priority,payload) VALUES(?,?,?,?)",
                   (rule, now, priority, json.dumps(payload, ensure_ascii=False)))
        db.execute("""DELETE FROM ntfy_queue WHERE id IN (SELECT id FROM ntfy_queue
            ORDER BY priority DESC, id DESC LIMIT -1 OFFSET ?)""", (MAX_PENDING,))

    def event(self, db, event, now):
        rule = event["event_type"]
        if not self.enabled or rule not in self.events or rule not in EVENTS:
            return
        priority, tags, fr, en = EVENTS[rule]
        if rule == "block_found":
            body = ("Candidat local, confirmation réseau à vérifier." if self.fr else
                    "Local candidate; network acceptance must be verified.")
            if "height" in event:
                body += f" {'Hauteur' if self.fr else 'Height'} {event['height']}."
            difficulty = number(event.get("difficulty"))
            if difficulty is not None:
                body += f" Diff. {difficulty:.4g}."
        elif rule == "new_record":
            body = f"Diff. {event['difficulty']:.4g}"
        elif rule == "update":
            body = str(event["tag"])
        else:
            body = "Vérifier le pool actif." if self.fr else "Check the active pool."
        self.push(db, rule, now, priority, tags, fr if self.fr else en, body)

    def condition(self, db, rule, now, boot, bad, clear, title, message, tag="warning", priority=4, delay=None):
        if not self.enabled or rule not in self.events:
            return
        row = db.execute("SELECT active,since,last,boot FROM ntfy_states WHERE rule=?", (rule,)).fetchone()
        active, since, last, old_boot = row or (0, None, now, boot)
        # A long telemetry gap or reboot cannot count toward continuous dwell.
        if old_boot != boot:
            active, since = 0, None
        if now < last or now-last > 45:
            since = None
        duration = self.delay if delay is None else delay
        if (not active and bad) or (active and clear):
            since = now if since is None else since
            if now-since >= duration:
                active = 1-active
                since = None
                if active:
                    self.push(db, rule, now, priority, tag, title, message)
                else:
                    self.push(db, "resolved", now, 3, "white_check_mark",
                              "Retour à la normale" if self.fr else "Back to normal", title)
        else:
            since = None
        db.execute("INSERT OR REPLACE INTO ntfy_states VALUES(?,?,?,?,?)", (rule, active, since, now, boot))

    def sample(self, db, info, now):
        if not self.enabled:
            return
        boot = str(info["bootId"])
        running = not (info.get("miningPaused") or info.get("poolsUnavailable") or
                       info.get("power_fault") or info.get("hardware_fault") or info.get("overheat_mode") or info.get("recovery"))
        at = info.get("autoTune") or {}
        settled = running and (number(info.get("uptimeSeconds")) or 0) >= 300 and at.get("phase") not in ("testing", "rollback", "halted")
        expected, rate = number(info.get("expectedHashrate")), number(info.get("hashRate_1m"))
        for rule, (field, _, _, margin, unit, priority, tag, fr, en) in RULES.items():
            value = (100*rate/expected if expected and expected > 0 and rate is not None and rate >= 0 else None) if field == "hash_ratio" else number(info.get(field))
            valid = value is not None and value >= 0 and (field not in ("temp", "vrTemp") or value > 0)
            if rule in ("errors", "low_hashrate") and not settled:
                valid = False
            limit = self.thresholds[rule]
            low = rule == "low_hashrate"
            bad = valid and (value < limit if low else value >= limit)
            clear = valid and (value >= limit+margin if low else value <= limit-margin)
            body = f"{value:.1f} {unit} ({'seuil' if self.fr else 'threshold'} {limit:g} {unit})" if valid else ""
            self.condition(db, rule, now, boot, bad, clear, fr if self.fr else en, body, tag, priority)
        raw_flags = number(info.get("healthFlags"))
        for rule, (bit, fr, en, tag) in FLAGS.items():
            bad = raw_flags is not None and bool(int(raw_flags) & bit)
            self.condition(db, rule, now, boot, bad, running and raw_flags is not None and not bad,
                           fr if self.fr else en, "Vérifier le mineur." if self.fr else "Check the miner.", tag, delay=0)
        for rule, bad, fr, en in (
            ("fault", bool(info.get("power_fault") or info.get("hardware_fault") or info.get("overheat_mode") or at.get("phase") == "halted"),
             "Défaut matériel ou arrêt de sécurité", "Hardware fault or safety stop"),
            ("recovery", bool(info.get("recovery")), "Mode récupération", "Recovery mode"),
            ("pool_unavailable", bool(info.get("poolsUnavailable")), "Pool indisponible", "Pool unavailable"),
        ):
            self.condition(db, rule, now, boot, bad, not bad, fr if self.fr else en,
                           "Vérifier le mineur." if self.fr else "Check the miner.", delay=0 if rule != "pool_unavailable" else self.delay)

    def availability(self, db, now, offline):
        with db:
            self.condition(db, "offline", now, "", offline, not offline,
                           "Mineur hors ligne" if self.fr else "Miner offline",
                           "Trois lectures consécutives ont échoué." if self.fr else "Three consecutive polls failed.",
                           "warning", delay=0)

    def send(self, payload):
        data = json.dumps(dict(payload, topic=self.topic), ensure_ascii=False).encode("utf-8")
        headers = {"Content-Type": "application/json; charset=utf-8"}
        if self.token:
            headers["Authorization"] = "Bearer " + self.token
        req = urllib.request.Request(self.url, data, headers, method="POST")
        with urllib.request.build_opener(NoRedirect()).open(req, timeout=4) as response:
            response.read(1024)

    def drain(self, db, now):
        if not self.enabled:
            return
        with db:
            db.execute("DELETE FROM ntfy_queue WHERE (rule!='block_found' AND t<?) OR t<?",
                       (now-86400, now-31*86400))
            row = db.execute("SELECT id,rule,payload,attempts FROM ntfy_queue WHERE retry<=? ORDER BY priority DESC,id LIMIT 1", (now,)).fetchone()
            if not row:
                return
            ident, rule, payload, attempts = row
            if rule not in self.events:
                db.execute("DELETE FROM ntfy_queue WHERE id=?", (ident,))
                return
            try:
                self.send(json.loads(payload))
            except Exception:
                db.execute("UPDATE ntfy_queue SET attempts=?,retry=? WHERE id=?",
                           (attempts+1, now+min(3600, 30*2**min(attempts, 7)), ident))
                print("ntfy delivery pending", flush=True)
                return
            db.execute("DELETE FROM ntfy_queue WHERE id=?", (ident,))


if __name__ == "__main__":
    import os
    import sys
    notifier = Ntfy(os.environ.get, os.environ.get("DEVICE_ID", "starminer"))
    if sys.argv[1:] != ["--test"] or not notifier.enabled:
        sys.exit("Set NTFY_TOPIC and use --test to send one test notification.")
    try:
        notifier.send(dict(title="StarMiner · Test", message="ntfy OK", priority=3, tags=["white_check_mark"]))
    except Exception:
        sys.exit("ntfy test failed; check server, topic and credentials.")
