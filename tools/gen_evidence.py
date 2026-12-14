#!/usr/bin/env python3
# Copyright 2026 InfuSafe-QNX contributors
# SPDX-License-Identifier: Apache-2.0
#
# Simulation only. Not a medical device. Not for clinical use.
#
# Hazard -> control -> test -> measured result.
# Reads faultctl's results JSON, data/hazards.json, and an optional
# unit-test JSONL. Writes Markdown and HTML. No third-party packages.

import argparse
import html
import json
import os
import sys


def load_json(path):
    with open(path, "r", encoding="utf-8") as fh:
        return json.load(fh)


def load_jsonl(path):
    rows = []
    if not path or not os.path.isfile(path):
        return rows
    with open(path, "r", encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if not line:
                continue
            rows.append(json.loads(line))
    return rows


def us_text(value):
    if value is None:
        return "n/a"
    try:
        us = int(value)
    except (TypeError, ValueError):
        return "n/a"
    if us >= 1000:
        return "%d us (%.2f ms)" % (us, us / 1000.0)
    return "%d us" % us


def scenario_map(results):
    out = {}
    for row in results.get("scenarios", []):
        out[row.get("id")] = row
    return out


def unit_hit(units, name):
    if not name:
        return None
    for item in units:
        if item.get("name") == name:
            return item
    return None


def build_rows(hazards, results, units):
    by_id = scenario_map(results)
    rows = []
    for hazard in hazards:
        scen = by_id.get(hazard.get("scenario")) if hazard.get("scenario") else None
        unit = unit_hit(units, hazard.get("unit_test"))
        if scen is None and unit is not None:
            rows.append({
                "hazard_id": hazard["id"],
                "hazard": hazard["hazard"],
                "harm": hazard["harm"],
                "control": hazard["control"],
                "standard": hazard["standard"],
                "test": unit.get("name", ""),
                "passed": "pass" if unit.get("pass") else "fail",
                "e2e": "unit test",
                "stop": "n/a",
                "alarm": "",
                "fidelity": "host-unit",
                "budget": "n/a",
                "notes": "Covered by the host unit test, not by a faultctl injection.",
            })
            continue
        if scen is None:
            rows.append({
                "hazard_id": hazard["id"],
                "hazard": hazard["hazard"],
                "harm": hazard["harm"],
                "control": hazard["control"],
                "standard": hazard["standard"],
                "test": hazard.get("scenario") or "",
                "passed": "not measured",
                "e2e": "n/a",
                "stop": "n/a",
                "alarm": "",
                "fidelity": "",
                "budget": "",
                "notes": "No matching scenario in the results JSON.",
            })
            continue
        passed = "pass" if scen.get("passed") else "fail"
        if scen.get("skipped"):
            passed = "skipped"
        rows.append({
            "hazard_id": hazard["id"],
            "hazard": hazard["hazard"],
            "harm": hazard["harm"],
            "control": hazard["control"],
            "standard": hazard["standard"],
            "test": scen.get("id", ""),
            "passed": passed,
            "e2e": us_text(scen.get("e2e_us")),
            "stop": us_text(scen.get("supervisor_us")),
            "alarm": scen.get("alarm") or "",
            "fidelity": scen.get("fidelity") or "",
            "budget": "yes" if scen.get("within_design_budget") else "no",
            "notes": scen.get("notes") or "",
        })
    return rows


def render_markdown(results, rows, units):
    platform = results.get("platform", "unknown")
    lines = []
    lines.append("# InfuSafe-QNX evidence report")
    lines.append("")
    lines.append("**Simulation only. Not a medical device. Not for clinical use.**")
    lines.append("")
    lines.append("Platform: `%s`." % platform)
    lines.append("")
    lines.append(results.get("timings", ""))
    lines.append("")
    lines.append("Design budgets: detection-to-safe-state end to end %s, "
                 "stop-line send %s. Hash chain: **%s**."
                 % (us_text(results.get("design_e2e_us")),
                    us_text(results.get("design_stop_us")),
                    "ok" if results.get("hash_chain_ok") else "FAIL"))
    lines.append("")
    lines.append("Host numbers are indicative. A QEMU run without KVM is slower "
                 "than the design budget and must be copied into the README results "
                 "table separately. `within_design_budget` compares the measured "
                 "end-to-end time with the QNX design value, not with the looser "
                 "Linux pass bar (1.5 s).")
    lines.append("")
    lines.append("| Hazard | Harm | Control | Test | Result | End to end | Stop line | Alarm | Within design |")
    lines.append("| --- | --- | --- | --- | --- | --- | --- | --- | --- |")
    for row in rows:
        lines.append("| %s %s | %s | %s | `%s` | %s | %s | %s | %s | %s |" % (
            row["hazard_id"], row["hazard"].replace("|", "/"),
            row["harm"].replace("|", "/"),
            row["control"].replace("|", "/"),
            row["test"], row["passed"], row["e2e"], row["stop"],
            row["alarm"], row["budget"]))
    lines.append("")
    lines.append("## Notes")
    lines.append("")
    for row in rows:
        lines.append("- **%s** (`%s`, fidelity `%s`): %s" % (
            row["hazard_id"], row["test"], row["fidelity"] or "n/a", row["notes"]))
    lines.append("")
    if units:
        failed = [u for u in units if not u.get("pass")]
        lines.append("## Host unit tests")
        lines.append("")
        lines.append("%d checks, %d failed." % (len(units), len(failed)))
        lines.append("")
        if failed:
            for item in failed:
                lines.append("- FAIL `%s`" % item.get("name", ""))
            lines.append("")
    lines.append("Standards named above are the design references for this "
                 "simulation. This repository does not claim conformance.")
    lines.append("")
    return "\n".join(lines)


def render_html(results, rows, units):
    platform = html.escape(str(results.get("platform", "unknown")))
    body = []
    body.append("<!DOCTYPE html>")
    body.append("<html lang=\"en\"><head><meta charset=\"utf-8\">")
    body.append("<title>InfuSafe-QNX evidence</title>")
    body.append("<style>")
    body.append("body{font-family:system-ui,sans-serif;margin:2rem;background:#0e1412;color:#e7efe9;}")
    body.append("h1{font-weight:560;letter-spacing:-0.02em;}")
    body.append(".banner{background:#3a2a12;color:#ffd7a1;padding:0.8rem 1rem;border-radius:8px;}")
    body.append("table{border-collapse:collapse;width:100%;font-size:0.92rem;}")
    body.append("th,td{border-bottom:1px solid #2a3a34;text-align:left;padding:0.45rem 0.4rem;vertical-align:top;}")
    body.append("th{color:#9fb8aa;font-weight:560;}")
    body.append(".pass{color:#8fd9a8;}.fail{color:#ff8d7a;}.skip{color:#e6c07b;}")
    body.append("code{color:#d5ecdf;}")
    body.append("</style></head><body>")
    body.append("<p class=\"banner\">Simulation only. Not a medical device. Not for clinical use.</p>")
    body.append("<h1>InfuSafe-QNX evidence</h1>")
    body.append("<p>Platform <code>%s</code>. Hash chain <strong>%s</strong>.</p>" % (
        platform, "ok" if results.get("hash_chain_ok") else "FAIL"))
    body.append("<p>%s</p>" % html.escape(str(results.get("timings", ""))))
    body.append("<table><thead><tr>")
    for col in ("Hazard", "Control", "Test", "Result", "End to end", "Stop line", "Alarm", "Design"):
        body.append("<th>%s</th>" % col)
    body.append("</tr></thead><tbody>")
    for row in rows:
        klass = "pass" if row["passed"] == "pass" else ("fail" if row["passed"] == "fail" else "skip")
        body.append("<tr>")
        body.append("<td><code>%s</code><br>%s<br><small>%s</small></td>" % (
            html.escape(row["hazard_id"]), html.escape(row["hazard"]), html.escape(row["harm"])))
        body.append("<td>%s<br><small>%s</small></td>" % (
            html.escape(row["control"]), html.escape(row["standard"])))
        body.append("<td><code>%s</code></td>" % html.escape(row["test"]))
        body.append("<td class=\"%s\">%s</td>" % (klass, html.escape(row["passed"])))
        body.append("<td>%s</td>" % html.escape(row["e2e"]))
        body.append("<td>%s</td>" % html.escape(row["stop"]))
        body.append("<td>%s</td>" % html.escape(row["alarm"]))
        body.append("<td>%s</td>" % html.escape(row["budget"]))
        body.append("</tr>")
    body.append("</tbody></table>")
    body.append("<h2>Notes</h2><ul>")
    for row in rows:
        body.append("<li><code>%s</code> %s</li>" % (
            html.escape(row["hazard_id"]), html.escape(row["notes"])))
    body.append("</ul>")
    if units:
        failed = [u for u in units if not u.get("pass")]
        body.append("<h2>Host unit tests</h2>")
        body.append("<p>%d checks, %d failed.</p>" % (len(units), len(failed)))
    body.append("</body></html>")
    return "\n".join(body)


def main(argv):
    parser = argparse.ArgumentParser(description="Build the InfuSafe evidence report")
    parser.add_argument("--results", required=True)
    parser.add_argument("--hazards", default="data/hazards.json")
    parser.add_argument("--units", default="")
    parser.add_argument("--out-dir", default="results")
    args = parser.parse_args(argv)
    results = load_json(args.results)
    hazards = load_json(args.hazards)
    units = load_jsonl(args.units)
    rows = build_rows(hazards, results, units)
    os.makedirs(args.out_dir, exist_ok=True)
    md_path = os.path.join(args.out_dir, "evidence.md")
    html_path = os.path.join(args.out_dir, "evidence.html")
    with open(md_path, "w", encoding="utf-8") as fh:
        fh.write(render_markdown(results, rows, units))
    with open(html_path, "w", encoding="utf-8") as fh:
        fh.write(render_html(results, rows, units))
    failed = [r for r in rows if r["passed"] == "fail"]
    print("wrote %s and %s (%d hazards, %d failed scenarios)" % (
        md_path, html_path, len(rows), len(failed)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
