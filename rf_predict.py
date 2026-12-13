"""Inference wrapper for the per-link Random Forest (train_rf_link.py).
Usage:
    p = LinkRiskPredictor("models/rf_link_model.joblib")
    # once per second, for every link:
    risk = p.update(link_id=3, delay_ms=4.2, loss_rate=0, queue_occ=0, link_up=1)
Keeps a per-link history (needed for rolling/diff features). Call update() once per
link per time step, in time order; call reset() at the start of every new run.
"""
import numpy as np
import pandas as pd
import joblib
from collections import defaultdict, deque


class LinkRiskPredictor:
    def __init__(self, path="models/rf_link_model.joblib"):
        art = joblib.load(path)
        self.model, self.features, self.W = art["model"], art["features"], art["W"]
        self.reset()

    def reset(self):
        self.delay_hist = defaultdict(lambda: deque(maxlen=3))
        self.traffic_hist = defaultdict(lambda: deque(maxlen=3))
        self.prev_delay = {}

    def _clean(self, delay_ms):
        # missing / "no traffic" (None, NaN or negative, e.g. -1) -> has_traffic=0, delay=0
        ok = delay_ms is not None and not np.isnan(delay_ms) and delay_ms >= 0
        return (float(delay_ms) if ok else 0.0), int(ok)

    def update(self, link_id, delay_ms, loss_rate=0, queue_occ=0, link_up=1):
        delay, has_traffic = self._clean(delay_ms)
        self.delay_hist[link_id].append(delay)
        self.traffic_hist[link_id].append(has_traffic)
        delay_diff = delay - self.prev_delay.get(link_id, delay)   # first sample -> 0
        self.prev_delay[link_id] = delay
        if link_up == 0:
            return 1.0                                  # already down
        row = {"delay": delay, "has_traffic": has_traffic,
               "delay_mean3": float(np.mean(self.delay_hist[link_id])),
               "delay_diff": delay_diff,
               "traffic_mean3": float(np.mean(self.traffic_hist[link_id]))}
        x = pd.DataFrame([row])[self.features]          # exact trained order
        return float(self.model.predict_proba(x)[0, 1])

    @staticmethod
    def level(risk):
        return "low" if risk <= 0.3 else ("med" if risk <= 0.7 else "high")