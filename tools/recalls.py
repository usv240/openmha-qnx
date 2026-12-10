#!/usr/bin/env python3
"""recalls.py: the NHTSA recalls in docs/impact.md, fetched from NHTSA's recall API and written out with
the fields that page uses, so every number there can be checked against the source.

    python tools/recalls.py > docs/results/nhtsa-recalls.txt

One record per campaign: number, manufacturer, units NHTSA lists as potentially affected, date received,
component, then NHTSA's summary and remedy text, unchanged. tools/check-numbers.py reads this file.
"""
import json
import sys
import urllib.request

# Each recall here is a required warning sound (FMVSS 208 seat-belt warning or FMVSS 141 pedestrian
# warning) that failed in the vehicle's audio or sound-generating software.
CAMPAIGNS = ["14V301", "22V045", "22V063", "22V953", "23V031", "24V153", "24V925", "25V389", "25V489", "25V691",
             "25V878", "26V415"]
API = "https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber="


def main():
    print("# NHTSA recall records, from " + API + "<campaign>")
    for c in CAMPAIGNS:
        with urllib.request.urlopen(API + c, timeout=30) as f:
            r = json.load(f)["results"][0]
        print()
        print(f"campaign {r['NHTSACampaignNumber']}")
        print(f"manufacturer {r['Manufacturer']}")
        print(f"units {r['PotentialNumberofUnitsAffected']}")
        print(f"received {r['ReportReceivedDate']}")
        print(f"component {r['Component']}")
        print(f"summary {' '.join(r['Summary'].split())}")
        print(f"remedy {' '.join(r['Remedy'].split())}")


if __name__ == "__main__":
    sys.exit(main())
