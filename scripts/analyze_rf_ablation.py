import re
from pathlib import Path
import pandas as pd
import matplotlib.pyplot as plt

root = Path("outputs/rf_ablation_batch")
pattern = re.compile(
    r"\[FLOW STATS\] Flow=\d+ TX=(\d+) RX=(\d+) Lost=\d+ "
    r"PDR=[\d.]+% AvgDelay=([\d.]+) ms Throughput=([\d.]+) Mbps"
)

rows = [
    {"Seed": 42, "RF": "On", "TX": 80, "RX": 79,
     "Delay_ms": 16.496203797, "Throughput_Mbps": 0.0862585},
    {"Seed": 42, "RF": "Off", "TX": 80, "RX": 80,
     "Delay_ms": 17.666975, "Throughput_Mbps": 0.0874928},
    {"Seed": 43, "RF": "On", "TX": 80, "RX": 79,
     "Delay_ms": 17.3921898734, "Throughput_Mbps": 0.0866675},
    {"Seed": 43, "RF": "Off", "TX": 80, "RX": 79,
     "Delay_ms": 18.4965291139, "Throughput_Mbps": 0.0880532},
]

for seed in (44, 45, 46):
    for rf in ("on", "off"):
        path = root / f"seed{seed}_rf{rf}_simulation.log"
        lines = path.read_text().splitlines()
        eligible = False
        flows = []

        for line in lines:
            if line.startswith("Flow ") and "Source port:" in line:
                eligible = (
                    "Source port: 49153" in line
                    and "Destination port: 9" in line
                )
            match = pattern.search(line)
            if match and eligible:
                tx, rx, delay, throughput = match.groups()
                flows.append((int(tx), int(rx), float(delay), float(throughput)))
                eligible = False

        if len(flows) != 2:
            raise RuntimeError(
                f"{path}: expected 2 main request flows, found {len(flows)}"
            )

        tx = sum(f[0] for f in flows)
        rx = sum(f[1] for f in flows)
        delay = sum(f[1] * f[2] for f in flows) / rx
        throughput = sum(f[3] for f in flows)

        if tx != 80:
            raise RuntimeError(f"{path}: expected 80 transmitted packets, found {tx}")

        rows.append({
            "Seed": seed, "RF": "On" if rf == "on" else "Off",
            "TX": tx, "RX": rx, "Delay_ms": delay,
            "Throughput_Mbps": throughput
        })

df = pd.DataFrame(rows)
df["PDR_percent"] = 100 * df["RX"] / df["TX"]
df = df[["Seed", "RF", "TX", "RX", "PDR_percent",
         "Delay_ms", "Throughput_Mbps"]]
df.to_csv(root / "five_seed_rf_ablation.csv", index=False)

summary = df.groupby("RF").agg(
    PDR_mean=("PDR_percent", "mean"),
    PDR_sd=("PDR_percent", "std"),
    Delay_mean_ms=("Delay_ms", "mean"),
    Delay_sd_ms=("Delay_ms", "std"),
    Throughput_mean_Mbps=("Throughput_Mbps", "mean"),
    Throughput_sd_Mbps=("Throughput_Mbps", "std"),
)
summary.to_csv(root / "five_seed_rf_ablation_summary.csv")

paired = df.pivot(index="Seed", columns="RF",
                  values=["PDR_percent", "Delay_ms", "Throughput_Mbps"])
diff = pd.DataFrame({
    "PDR_RF_on_minus_off_pp":
        paired["PDR_percent"]["On"] - paired["PDR_percent"]["Off"],
    "Delay_RF_on_minus_off_ms":
        paired["Delay_ms"]["On"] - paired["Delay_ms"]["Off"],
    "Throughput_RF_on_minus_off_Mbps":
        paired["Throughput_Mbps"]["On"] - paired["Throughput_Mbps"]["Off"],
})
diff.to_csv(root / "five_seed_rf_ablation_paired_differences.csv")

for metric, ylabel, filename in [
    ("PDR_percent", "PDR (%)", "five_seed_rf_ablation_pdr.png"),
    ("Delay_ms", "RX-weighted delay (ms)", "five_seed_rf_ablation_delay.png"),
    ("Throughput_Mbps", "Throughput (Mbps)", "five_seed_rf_ablation_throughput.png"),
]:
    ax = df.pivot(index="Seed", columns="RF", values=metric).plot(
        kind="bar", figsize=(8, 5)
    )
    ax.set_ylabel(ylabel)
    ax.set_xlabel("Random seed")
    ax.set_title(f"RF ablation across five matched seeds")
    plt.tight_layout()
    plt.savefig(root / filename, dpi=180)
    plt.close()

print("\nPER-SEED RESULTS")
print(df.round(6).to_string(index=False))
print("\nMEAN AND SAMPLE STANDARD DEVIATION")
print(summary.round(6).to_string())
print("\nPAIRED DIFFERENCES (RF ON - RF OFF)")
print(diff.round(6).to_string())
print("\nGenerated files in", root)
