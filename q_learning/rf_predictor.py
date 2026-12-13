from collections import defaultdict, deque
from pathlib import Path
import math

import joblib
import pandas as pd


MODEL_PATH = (
    Path(__file__).resolve().parent.parent
    / "models"
    / "rf_15node_model.joblib"
)

EXPECTED_FEATURES = [
    "delay",
    "delay_mean3",
    "delay_diff",
    "delay_diff2",
    "queue_occ",
    "weight",
]


class LinkRiskPredictor:
    """
    Predict link-failure risk using the trained RF v2 artifact.

    Each physical link has independent delay history.
    At most one observation is processed per simulation second.
    """

    def __init__(self, model_path=MODEL_PATH):
        artifact = joblib.load(model_path)

        self.model = artifact["model"]
        self.features = list(artifact["features"])
        self.horizon = int(artifact["W"])

        if self.features != EXPECTED_FEATURES:
            raise ValueError(
                "Unexpected RF feature order: "
                f"{self.features}"
            )

        if self.horizon != 2:
            raise ValueError(
                f"Expected prediction horizon 2, got {self.horizon}"
            )

        self.delay_history = defaultdict(lambda: deque(maxlen=3))
        self.previous_delay = {}
        self.previous_diff = {}
        self.last_slot = {}
        self.last_probability = {}

    def predict(self, link_id, simulation_time,
                delay_ms, queue_occ, weight):

        link_id = int(link_id)
        slot = math.floor(float(simulation_time) + 1e-9)

        # Reuse the result if this link was already processed
        # during the current one-second sampling interval.
        if self.last_slot.get(link_id) == slot:
            return self.last_probability[link_id]

        # A missing interval means the observations are no longer
        # consecutive, so restart this link's short-term history.
        previous_slot = self.last_slot.get(link_id)

        if previous_slot is not None and slot != previous_slot + 1:
            self.delay_history[link_id].clear()
            self.previous_delay.pop(link_id, None)
            self.previous_diff.pop(link_id, None)

        delay = (
            float(delay_ms)
            if delay_ms is not None and float(delay_ms) >= 0
            else 0.0
        )

        history = self.delay_history[link_id]
        history.append(delay)

        delay_mean3 = sum(history) / len(history)

        if link_id in self.previous_delay:
            delay_diff = delay - self.previous_delay[link_id]
            delay_diff2 = (
                delay_diff - self.previous_diff[link_id]
            )
        else:
            delay_diff = 0.0
            delay_diff2 = 0.0

        row = {
            "delay": delay,
            "delay_mean3": delay_mean3,
            "delay_diff": delay_diff,
            "delay_diff2": delay_diff2,
            "queue_occ": float(queue_occ),
            "weight": float(weight),
        }

        features = pd.DataFrame(
            [[row[name] for name in self.features]],
            columns=self.features
        )

        probability = float(
            self.model.predict_proba(features)[0][1]
        )

        self.previous_delay[link_id] = delay
        self.previous_diff[link_id] = delay_diff
        self.last_slot[link_id] = slot
        self.last_probability[link_id] = probability

        return probability
