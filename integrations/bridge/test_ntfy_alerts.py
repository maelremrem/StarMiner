import json
import unittest
from unittest.mock import patch

import bridge
from ntfy_alerts import Ntfy, NoRedirect


class NtfyTest(unittest.TestCase):
    def setUp(self):
        self.db = bridge.db_open(":memory:")
        self.addCleanup(self.db.close)
        self.info = dict(bootId=1, quietActive=False, candidateCount=0, candidateHeight=950000,
                         candidateDifficulty=1e12, bestDiff=100, hashRate=1200, power=21,
                         temp=55, vrTemp=70, errorPercentage=0.2, expectedHashrate=1200,
                         hashRate_1m=1200, uptimeSeconds=600, healthFlags=0,
                         autoTune={"phase": "stable", "profile": "eco"})

    def setup_notifier(self, events, **kwargs):
        config = dict(NTFY_TOPIC="test-private", NTFY_EVENTS=events,
                      NTFY_LANGUAGE="fr", NTFY_DURATION_SECONDS="20")
        config.update(kwargs)
        notifier = Ntfy(config.get, "starminer")
        notifier.init(self.db)
        return notifier

    def sample(self, notifier, *times):
        for now in times:
            with self.db:
                notifier.sample(self.db, self.info, now)

    def queue(self):
        return [(rule, json.loads(payload)) for rule, payload in
                self.db.execute("SELECT rule,payload FROM ntfy_queue ORDER BY id")]

    def test_independent_thresholds_and_hysteresis(self):
        n = self.setup_notifier("asic_temp,vr_temp,errors,resolved")
        self.info.update(temp=68, vrTemp=89, errorPercentage=3.4, power=30)
        self.sample(n, 100,110)
        self.assertEqual(self.queue(), [])
        self.sample(n, 120,130)
        self.assertEqual([rule for rule,_ in self.queue()], ["asic_temp","vr_temp","errors"])
        self.assertIn("68.0 °C", self.queue()[0][1]["message"])
        self.info.update(temp=64,vrTemp=84,errorPercentage=1.8)
        self.sample(n,140,150,160)
        self.assertEqual(len(self.queue()),3)
        self.info.update(temp=60,vrTemp=80,errorPercentage=1)
        self.sample(n,170,180,190,200)
        self.assertEqual([rule for rule,_ in self.queue()][3:], ["resolved"]*3)

    def test_dwell_resets_after_gap_and_reboot(self):
        n = self.setup_notifier("asic_temp")
        self.info["temp"] = 70
        self.sample(n,100,110,200,210)
        self.assertEqual(self.queue(),[])
        self.info["bootId"] = 2
        self.sample(n,220,230)
        self.assertEqual(self.queue(),[])
        self.sample(n,240)
        self.assertEqual(len(self.queue()),1)

    def test_pause_missing_values_and_tuning(self):
        n = self.setup_notifier("low_hashrate,errors,resolved")
        self.info.update(hashRate_1m=400,errorPercentage=5,miningPaused=True)
        self.sample(n,100,110,120)
        self.info["miningPaused"] = False
        self.info["autoTune"]["phase"] = "testing"
        self.sample(n,130,140,150)
        self.assertEqual(self.queue(),[])
        self.info["autoTune"]["phase"] = "stable"
        self.sample(n,160,170,180)
        self.assertEqual({rule for rule,_ in self.queue()},{"low_hashrate","errors"})
        self.info.pop("hashRate_1m")
        self.info.pop("errorPercentage")
        self.sample(n,190,200,210)
        self.assertEqual(len(self.queue()),2)

    def test_offline_and_flags(self):
        n = self.setup_notifier("offline,fan,supply,sensor,fault,resolved")
        n.availability(self.db,100,True)
        n.availability(self.db,110,True)
        n.availability(self.db,120,False)
        self.info.update(healthFlags=19,hardware_fault="error")
        self.sample(n,130,140)
        self.assertEqual([rule for rule,_ in self.queue()],["offline","resolved","fan","supply","sensor","fault"])

    def test_block_candidate_baseline_and_priority(self):
        n = self.setup_notifier("block_found,asic_temp")
        self.info.update(candidateCount=1,temp=70)
        bridge.ingest(self.db,self.info,100,n)
        bridge.ingest(self.db,self.info,110,n)
        self.info["candidateCount"] = 2
        bridge.ingest(self.db,self.info,120,n)
        bridge.ingest(self.db,self.info,130,n)
        jobs = self.queue()
        self.assertEqual([rule for rule,_ in jobs],["block_found","asic_temp"])
        self.assertEqual(jobs[0][1]["priority"],5)
        self.assertIn("confirmation réseau",jobs[0][1]["message"])
        with patch.object(n,"send") as send:
            n.drain(self.db,130)
            send.assert_called_once_with(jobs[0][1])
        self.assertEqual(len(self.queue()),1)

    def test_retry_and_independence_from_mqtt(self):
        n = self.setup_notifier("offline")
        n.availability(self.db,100,True)
        with patch.object(n,"send",side_effect=OSError) as send:
            n.drain(self.db,100)
            n.drain(self.db,120)
            send.assert_called_once()
        self.assertEqual(self.db.execute("SELECT attempts,retry FROM ntfy_queue").fetchone(),(1,130))
        with patch.object(n,"send") as send:
            n.drain(self.db,130)
            send.assert_called_once()
        self.assertEqual(self.queue(),[])

    def test_configuration_security(self):
        n = Ntfy({}.get,"starminer")
        self.assertFalse(n.enabled)
        for settings in (dict(NTFY_URL="http://example.org",NTFY_TOKEN="secret",NTFY_ALLOW_HTTP="1"),
                         dict(NTFY_URL="https://user:pass@example.org"),
                         dict(NTFY_TOPIC="bad/topic"),dict(NTFY_EVENTS="typo"),
                         dict(NTFY_ASIC_TEMP="nan")):
            config = dict(NTFY_TOPIC="private")
            config.update(settings)
            with self.assertRaises(ValueError):
                Ntfy(config.get,"starminer")
        n = self.setup_notifier("offline",NTFY_TOKEN="sample-token")
        with patch("ntfy_alerts.urllib.request.build_opener") as opener:
            n.send(dict(title="test",message="test",priority=4,tags=["warning"]))
            self.assertIsInstance(opener.call_args.args[0],NoRedirect)
            req = opener.return_value.open.call_args.args[0]
            self.assertEqual(req.full_url,"https://ntfy.sh/")
            self.assertEqual(req.get_header("Authorization"),"Bearer sample-token")
            self.assertEqual(json.loads(req.data)["topic"],"test-private")

    def test_disabled_events(self):
        n = self.setup_notifier("")
        self.info.update(temp=70,healthFlags=19,hardware_fault="error")
        self.sample(n,100,110,120)
        n.availability(self.db,130,True)
        self.assertEqual(self.queue(),[])
