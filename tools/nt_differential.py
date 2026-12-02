#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Strict offline Windows-reference vs NT Native Linux JSONL comparison."""
import argparse
import collections
import hashlib
import json
from pathlib import Path
import sys

def unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key {key}")
        result[key] = value
    return result

def load(path, guest=False):
    data = Path(path).read_bytes()
    rows = [json.loads(line, object_pairs_hook=unique)
            for line in data.decode("utf-8-sig").splitlines()]
    if len(rows) < 2 or any(not isinstance(x, dict) for x in rows):
        raise ValueError("invalid log")
    header, summary = rows[0], rows[-1]
    if header.get("kind") != "header" or header.get("schema") != 2 or summary.get("kind") != "summary":
        raise ValueError("complete schema-2 log required")
    if guest and header.get("tool") != "NT-Native-Differential":
        raise ValueError("candidate must be a guest observation log")
    if not guest and header.get("tool") != "NT-Windows-Probe":
        raise ValueError("reference must be a Windows probe log")
    counts, occurrences, cases = collections.Counter(), collections.Counter(), {}
    for row in rows[1:-1]:
        name, status = row.get("id"), row.get("status")
        if row.get("kind") != "case" or not isinstance(name, str) or not name:
            raise ValueError("invalid case")
        if status not in (("OBSERVED", "ERROR", "SKIP", "MISSING") if guest else ("OBSERVED", "ERROR", "SKIP")):
            raise ValueError("invalid observation status")
        # A partial candidate must explicitly identify the original occurrence;
        # never align by the order of its reduced set of cases.
        occurrence = row.get("occurrence") if guest else occurrences[name]
        if type(occurrence) is not int or occurrence < 0:
            raise ValueError(f"missing/invalid occurrence: {name}")
        key = (name, occurrence)
        if key in cases:
            raise ValueError(f"duplicate case: {key}")
        occurrences[name] += 1
        counts[status] += 1
        cases[key] = row
    expected = {"cases": len(cases), "observed": counts["OBSERVED"],
                "errors": counts["ERROR"], "skips": counts["SKIP"]}
    if guest:
        expected["missing"] = counts["MISSING"]
    if any(type(summary.get(k)) is not int or summary[k] != v for k,v in expected.items()):
        raise ValueError("inconsistent summary")
    return header, cases, hashlib.sha256(data).hexdigest()

def compare(reference, candidate):
    wh, wc, wsha = load(reference)
    gh, gc, gsha = load(candidate, guest=True)
    for left,right in (("version","reference_version"),("windows_build","reference_windows_build"),
                       ("token_elevated","reference_token_elevated"),("architecture","architecture")):
        if wh.get(left) is None or wh[left] != gh.get(right):
            raise ValueError(f"reference profile mismatch: {left}")
    if not wc:
        raise ValueError("empty reference")
    extras = sorted(gc.keys() - wc.keys())
    if extras:
        raise ValueError(f"unknown candidate cases: {extras}")
    counts = collections.Counter()
    details = []
    for key, w in wc.items():
        g = gc.get(key)
        differences, absent = {}, []
        if w["status"] != "OBSERVED" or g is None or g["status"] in ("ERROR","SKIP"):
            status = "UNTESTED"
        elif g["status"] == "MISSING":
            status = "MISSING"
        else:
            fields = set(w) - {"kind","id","status","occurrence"}
            absent = sorted(fields - g.keys())
            for field in sorted(fields & g.keys()):
                if type(w[field]) is not type(g[field]) or w[field] != g[field]:
                    differences[field] = {"windows": w[field], "linux": g[field]}
            status = ("FAIL" if differences else "UNTESTED" if not fields or len(absent)==len(fields)
                      else "PARTIAL" if absent else "PASS")
        counts[status] += 1
        details.append({"id": key[0], "occurrence":key[1], "result":status,
                        "differences":differences,"missing_fields":absent})
    return {"reference_sha256":wsha,"candidate_sha256":gsha,"reference_version":wh["version"],
            "windows_build":wh["windows_build"],"reference_token_elevated":wh["token_elevated"],
            "candidate_commit":gh.get("commit"),"total":len(wc),
            "counts":{k:counts[k] for k in ("PASS","PARTIAL","FAIL","MISSING","UNTESTED")},
            "strict_percent":100*counts["PASS"]/len(wc),"cases":details}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference")
    parser.add_argument("candidate")
    parser.add_argument("-o","--output")
    parser.add_argument("--require-all",action="store_true",help="nonzero unless every reference case passes")
    args = parser.parse_args()
    try:
        report = compare(args.reference,args.candidate)
        result = json.dumps(report,indent=2,ensure_ascii=False)+"\n"
        if args.output:
            Path(args.output).write_text(result,encoding="utf-8")
        print(json.dumps({k:v for k,v in report.items() if k!="cases"},ensure_ascii=False))
        return 1 if args.require_all and report["counts"]["PASS"] != report["total"] else 0
    except (OSError,ValueError,TypeError) as error:
        print(f"invalid differential evidence: {error}",file=sys.stderr)
        return 2

if __name__ == "__main__":
    sys.exit(main())
