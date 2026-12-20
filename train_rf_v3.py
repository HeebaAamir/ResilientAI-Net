from pathlib import Path

import joblib
import numpy as np
import pandas as pd
from sklearn.ensemble import RandomForestClassifier

DATA = Path("data/resilientai_15node_queue_dataset.csv")
OUTPUT = Path("models/rf_15node_v3.joblib")

FEATURES = [
    "delay",
    "delay_mean3",
    "delay_diff",
    "delay_diff2",
    "has_delay",
]

HORIZON = 2
RUNS = [3, 4, 5, 6]


def prepare_data():
    df = pd.read_csv(DATA)
    df = df[df["run_id"].isin(RUNS)].copy()
    df = df.sort_values(
        ["run_id", "link_id", "time"]
    ).reset_index(drop=True)

    grouped = df.groupby(["run_id", "link_id"], sort=False)

    future = pd.concat(
        [
            grouped["link_up"].shift(-k)
            for k in range(1, HORIZON + 1)
        ],
        axis=1,
    )

    eligible = (df["link_up"] == 1) & future.notna().all(axis=1)
    reconstructed = (
        (df["link_up"] == 1) & (future.min(axis=1) == 0)
    ).astype(int)

    if not np.array_equal(
        reconstructed[eligible].to_numpy(),
        df.loc[eligible, "future_failure"].to_numpy(),
    ):
        raise ValueError("Stored labels do not match reconstructed labels")

    df = df.loc[eligible].copy()
    grouped = df.groupby(["run_id", "link_id"], sort=False)

    df["has_delay"] = (df["delay_ms"] >= 0).astype(int)
    df["delay"] = df["delay_ms"].where(
        df["delay_ms"] >= 0, 0.0
    )

    df["delay_mean3"] = grouped["delay"].transform(
        lambda s: s.rolling(3, min_periods=1).mean()
    )
    df["delay_diff"] = grouped["delay"].diff().fillna(0)
    df["delay_diff2"] = (
        df.groupby(["run_id", "link_id"])["delay_diff"]
        .diff()
        .fillna(0)
    )

    df["label"] = df["future_failure"].astype(int)

    return df


def main():
    df = prepare_data()

    if df.empty or df["label"].nunique() != 2:
        raise ValueError("Training data must contain both classes")

    model = RandomForestClassifier(
        n_estimators=500,
        max_depth=6,
        min_samples_leaf=2,
        class_weight="balanced",
        random_state=42,
        n_jobs=-1,
    )

    model.fit(df[FEATURES], df["label"])

    artifact = {
        "model": model,
        "features": FEATURES,
        "W": HORIZON,
        "version": 3,
        "training_runs": RUNS,
        "training_rows": len(df),
        "positive_labels": int(df["label"].sum()),
        "threshold": 0.5,
    }

    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    joblib.dump(artifact, OUTPUT)

    print("V3 model saved:", OUTPUT)
    print("Features:", FEATURES)
    print("Training runs:", RUNS)
    print("Training rows:", len(df))
    print("Positive labels:", int(df["label"].sum()))
    print("Negative labels:", int((df["label"] == 0).sum()))
    print("Threshold:", artifact["threshold"])
    print("Original RF model was not modified.")


if __name__ == "__main__":
    main()
