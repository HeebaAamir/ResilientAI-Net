"""
ResilientAI-Net  -  Random Forest v2 (15-node dataset)
Run:  python3 train_rf_v2.py
Produces (in outputs/):
  summary_feature_sets.csv   leakage / shortcut ablation (mean +- 95% CI over 5 seeds)
  summary_horizon.csv        effect of prediction horizon W
  summary_threshold.csv      effect of risk threshold
  lead_time.csv              lead time per threshold
  risk_scores_15node.csv     per-link risk file for Q-learning (seed 42, out-of-run scores)
  pr_curve.png               PR curve
and models/rf_15node_model.joblib
"""
import os, joblib
import numpy as np, pandas as pd
from scipy import stats
from sklearn.ensemble import RandomForestClassifier
from sklearn.metrics import (average_precision_score, precision_score, recall_score,
                             f1_score, confusion_matrix, precision_recall_curve)

DATA = "data/resilientai_15node_dataset.csv"
SEEDS = [42, 43, 44, 45, 46]
W_DEFAULT, TH_DEFAULT, N_FOLDS = 2, 0.5, 5
os.makedirs("outputs", exist_ok=True); os.makedirs("models", exist_ok=True)

# ------------------------------------------------------------------ load + clean
raw = pd.read_csv(DATA).sort_values(["run_id", "link_id", "time"]).reset_index(drop=True)
raw["has_traffic"] = (raw["delay_ms"] >= 0).astype(int)          # -1 = not measured
raw["delay"] = raw["delay_ms"].where(raw["delay_ms"] >= 0, 0.0)
raw["loss"] = raw["loss_rate"].where(raw["loss_rate"] >= 0, 0.0)
g = raw.groupby(["run_id", "link_id"])
raw["delay_mean3"] = g["delay"].transform(lambda s: s.rolling(3, min_periods=1).mean())
raw["delay_diff"] = g["delay"].diff().fillna(0)
raw["delay_diff2"] = raw.groupby(["run_id", "link_id"])["delay_diff"].diff().fillna(0)
raw["traffic_mean3"] = g["has_traffic"].transform(lambda s: s.rolling(3, min_periods=1).mean())
# first second at which each link is down (its failure time)
ft = raw[raw.link_up == 0].groupby(["run_id", "link_id"])["time"].min().rename("fail_time")
raw = raw.join(ft, on=["run_id", "link_id"])

FEATURE_SETS = {
    "full":              ["delay", "delay_mean3", "delay_diff", "delay_diff2", "queue_occ",
                          "has_traffic", "traffic_mean3", "weight"],
    "no_traffic_flags":  ["delay", "delay_mean3", "delay_diff", "delay_diff2", "queue_occ", "weight"],
    "delay_only":        ["delay", "delay_mean3", "delay_diff", "delay_diff2"],
    "delay_no_weight_no_diff": ["delay", "delay_mean3"],
    # --- deliberately 'cheating' controls: if these score high, the data has shortcuts ---
    "CONTROL_time_only": ["time"],
    "CONTROL_link_id_only": ["link_id"],
    "CONTROL_time+link":  ["time", "link_id"],
}
# keep only features that are not constant
def usable(cols): return [c for c in cols if raw[c].nunique() > 1]

def make_labels(W):
    d = raw.copy()
    gg = d.groupby(["run_id", "link_id"])["link_up"]
    fut = pd.concat([gg.shift(-k) for k in range(1, W + 1)], axis=1)
    d["label"] = ((d["link_up"] == 1) & (fut.min(axis=1) == 0)).astype(int)
    d["has_window"] = fut.notna().all(axis=1)
    return d[(d.link_up == 1) & d.has_window].copy()

def run_folds(runs, seed):
    u = np.array(sorted(runs.unique())); rng = np.random.RandomState(seed); rng.shuffle(u)
    fold_of = {r: i % N_FOLDS for i, r in enumerate(u)}
    return runs.map(fold_of).values

def oof_scores(d, feats, seed):
    folds = run_folds(d["run_id"], seed); oof = np.zeros(len(d))
    for f in range(N_FOLDS):
        tr, te = folds != f, folds == f
        rf = RandomForestClassifier(n_estimators=200, max_depth=6, min_samples_leaf=3,
                                    class_weight="balanced", random_state=seed, n_jobs=-1)
        rf.fit(d.loc[tr, feats], d.loc[tr, "label"])
        oof[te] = rf.predict_proba(d.loc[te, feats])[:, 1]
    return oof

def point_metrics(y, p, th):
    pred = (p >= th).astype(int)
    tn, fp, fn, tp = confusion_matrix(y, pred, labels=[0, 1]).ravel()
    return dict(precision=precision_score(y, pred, zero_division=0), recall=recall_score(y, pred),
                f1=f1_score(y, pred, zero_division=0), false_alarm=fp / (fp + tn), tp=tp, fp=fp, fn=fn, tn=tn)

def lead_time(d, p, th):
    """seconds of continuous alert (risk>=th) immediately before the link goes down"""
    d = d.assign(risk=p); leads = []
    for (r, l), grp in d[d.fail_time.notna()].groupby(["run_id", "link_id"]):
        grp = grp.sort_values("time"); fail = grp.fail_time.iloc[0]
        before = grp[grp.time < fail]
        if before.empty: continue
        n = 0
        for v in before.sort_values("time", ascending=False)["risk"]:
            if v >= th: n += 1
            else: break
        leads.append(n)
    leads = np.array(leads)
    return dict(detected_frac=(leads > 0).mean(), mean_lead_all=leads.mean(),
                mean_lead_detected=leads[leads > 0].mean() if (leads > 0).any() else 0.0, n_failures=len(leads))

def ci95(x):
    x = np.asarray(x, float); n = len(x)
    h = stats.t.ppf(0.975, n - 1) * x.std(ddof=1) / np.sqrt(n) if n > 1 else 0
    return x.mean(), h

def summarize(rows, keys):
    df = pd.DataFrame(rows); out = []
    for k, grp in df.groupby(keys, sort=False):
        rec = dict(zip(keys if isinstance(keys, list) else [keys], k if isinstance(k, tuple) else [k]))
        for m in [c for c in grp.columns if c not in keys and c != "seed"]:
            mu, h = ci95(grp[m]); rec[m] = f"{mu:.3f} +- {h:.3f}"
        out.append(rec)
    return pd.DataFrame(out)

# ------------------------------------------------------------------ 1) feature-set / leakage ablation
d2 = make_labels(W_DEFAULT)
print(f"W={W_DEFAULT}: rows={len(d2)} runs={d2.run_id.nunique()} positives={d2.label.sum()} "
      f"prevalence={d2.label.mean():.4f}  (PR-AUC of a random guesser ~ prevalence)")
rows = []
for name, cols in FEATURE_SETS.items():
    feats = usable(cols)
    for s in SEEDS:
        p = oof_scores(d2, feats, s)
        rows.append(dict(feature_set=name, seed=s, pr_auc=average_precision_score(d2.label, p),
                         **{k: v for k, v in point_metrics(d2.label, p, TH_DEFAULT).items()
                            if k in ("precision", "recall", "f1", "false_alarm")}))
t1 = summarize(rows, ["feature_set"]); t1.to_csv("outputs/summary_feature_sets.csv", index=False)
print("\n=== FEATURE-SET ABLATION (th=0.5, mean +- 95% CI, 5 seeds) ==="); print(t1.to_string(index=False))

# ------------------------------------------------------------------ 2) horizon sweep (main feature set)
MAIN = "no_traffic_flags"; feats = usable(FEATURE_SETS[MAIN]); rows = []
for W in [1, 2, 3, 4]:
    dW = make_labels(W)
    for s in SEEDS:
        p = oof_scores(dW, feats, s)
        rows.append(dict(W=W, seed=s, positives=int(dW.label.sum()), pr_auc=average_precision_score(dW.label, p),
                         **{k: v for k, v in point_metrics(dW.label, p, TH_DEFAULT).items()
                            if k in ("precision", "recall", "f1", "false_alarm")}))
t2 = summarize(rows, ["W"]); t2.to_csv("outputs/summary_horizon.csv", index=False)
print(f"\n=== HORIZON SWEEP (features={MAIN}, th=0.5) ==="); print(t2.to_string(index=False))

# ------------------------------------------------------------------ 3) threshold sweep + lead time (W=2)
rows, rows_lt = [], []
for s in SEEDS:
    p = oof_scores(d2, feats, s)
    for th in [0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8]:
        m = point_metrics(d2.label, p, th)
        rows.append(dict(th=th, seed=s, **{k: m[k] for k in ("precision", "recall", "f1", "false_alarm")}))
        rows_lt.append(dict(th=th, seed=s, **lead_time(d2, p, th)))
t3 = summarize(rows, ["th"]); t3.to_csv("outputs/summary_threshold.csv", index=False)
t4 = summarize(rows_lt, ["th"]); t4.to_csv("outputs/lead_time.csv", index=False)
print("\n=== THRESHOLD SWEEP ==="); print(t3.to_string(index=False))
print("\n=== LEAD TIME (seconds of continuous alert before failure) ==="); print(t4.to_string(index=False))

# ------------------------------------------------------------------ 4) final model + risk file + PR curve
p42 = oof_scores(d2, feats, 42)
prec, rec, _ = precision_recall_curve(d2.label, p42)
try:
    import matplotlib; matplotlib.use("Agg"); import matplotlib.pyplot as plt
    plt.figure(figsize=(5, 4)); plt.plot(rec, prec, label=f"RF (PR-AUC={average_precision_score(d2.label, p42):.2f})")
    plt.axhline(d2.label.mean(), ls="--", c="gray", label="random"); plt.xlabel("Recall"); plt.ylabel("Precision")
    plt.legend(); plt.tight_layout(); plt.savefig("outputs/pr_curve.png", dpi=200)
except Exception as e: print("plot skipped:", e)

rf = RandomForestClassifier(n_estimators=200, max_depth=6, min_samples_leaf=3, class_weight="balanced",
                            random_state=42, n_jobs=-1).fit(d2[feats], d2["label"])
print("\nfeature importances:\n", pd.Series(rf.feature_importances_, feats).sort_values(ascending=False).round(3))
risk = raw.copy(); risk["risk"] = rf.predict_proba(risk[feats])[:, 1]
risk.loc[d2.index, "risk"] = p42                   # honest unseen-run scores where available
risk.loc[risk.link_up == 0, "risk"] = 1.0
risk["risk_level"] = pd.cut(risk["risk"], [-0.01, 0.3, 0.7, 1.01], labels=["low", "med", "high"])
risk[["run_id", "time", "link_id", "risk", "risk_level"]].round(3).to_csv("outputs/risk_scores_15node.csv", index=False)
joblib.dump({"model": rf, "features": feats, "W": W_DEFAULT}, "models/rf_15node_model.joblib")
print("saved outputs/*.csv, pr_curve.png, models/rf_15node_model.joblib")
