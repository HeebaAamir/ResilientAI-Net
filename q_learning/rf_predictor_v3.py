from collections import defaultdict, deque
from pathlib import Path
import math

import joblib
import pandas as pd


MODEL_PATH = (
    Path(__file__).resolve().parent.parent
    / "models"
    / "rf_15node_v3.joblib"
)

EXPECTED_FEATURES = [
    "delay",
    "delay_mean3",
    "delay_diff",
    "delay_diff2",
    "has_delay",
]


class LinkRiskPredictorV3:
    """
    V3 Random Forest predictor.

    Uses the five delay-based features from the V3 training pipeline.
    Each link maintains independent, three-sample delay history.
    Missing delay measurements are represented by has_delay=0.
    """

    def __init__(self, model_path=MODEL_PATH):
        artifact = joblib.load(model_path)

        self.model = artifact["model"]
        self.features = list(artifact["features"])
        self.horizon = int(artifact["W"])
        self.version = int(artifact.get("version", 0))

        if self.features != EXPECTED_FEATURES:
            raise ValueError(
                f"Unexpected V3 feature order: {self.features}"
            )

        if self.horizon != 2 or self.version != 3:
            raise ValueError(
                f"Unexpected V3 artifact metadata: "
                f"version={self.version}, horizon={self.horizon}"
            )

        if list(self.model.classes_) != [0, 1]:
            raise ValueError(
                f"Unexpected model classes: {self.model.classes_}"
            )

        self.delay_history = defaultdict(lambda: deque(maxlen=3))
        self.previous_delay = {}
        self.previous_diff = {}
        self.last_slot = {}
        self.last_probability = {}

    def predict(
        self,
        link_id,
        simulation_time,
        delay_ms,
        queue_occ=None,
        weight=None,
    ):
        link_id = int(link_id)
        simulation_time = float(simulation_time)

        if link_id < 0:
            raise ValueError("Invalid link ID")

        if not math.isfinite(simulation_time) or simulation_time < 0:
            raise ValueError("Invalid simulation time")

        slot = math.floor(simulation_time + 1e-9)

        # Reuse the prediction within the same sampling interval.
        if self.last_slot.get(link_id) == slot:
            return self.last_probability[link_id]

        # Reset short-term history if an observation interval was missed.
        previous_slot = self.last_slot.get(link_id)

        if previous_slot is not None and slot != previous_slot + 1:
            self.delay_history[link_id].clear()
            self.previous_delay.pop(link_id, None)
            self.previous_diff.pop(link_id, None)

        if delay_ms is None:
            has_delay = 0
            delay = 0.0
        else:
            delay_ms = float(delay_ms)

            if not math.isfinite(delay_ms):
                raise ValueError("Non-finite delay measurement")

            has_delay = int(delay_ms >= 0)
            delay = delay_ms if has_delay else 0.0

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
            "has_delay": has_delay,
        }

        features = pd.DataFrame(
            [[row[name] for name in self.features]],
            columns=self.features,
        )

        probability = float(
            self.model.predict_proba(features)[0][1]
        )

        if not math.isfinite(probability):
            raise ValueError("Model returned a non-finite probability")

        self.previous_delay[link_id] = delay
        self.previous_diff[link_id] = delay_diff
        self.last_slot[link_id] = slot
        self.last_probability[link_id] = probability

        return probability
