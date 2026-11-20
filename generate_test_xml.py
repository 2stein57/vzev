/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#!/usr/bin/env python3
"""
Generate schema-valid E66 (ValidatedMeteredData_15) XML test files
for the vzev billing tool. Includes a summed meter that is the aggregate
of all individual meters.
"""

import uuid
import random
from datetime import datetime, timedelta

# A-Team characters (5 individual + 1 summed)
METERS = {
    "CH11111111111111111111111111111111": "John \"Hannibal\" Smith",
    "CH22222222222222222222222222222222": "Templeton \"Faceman\" Peck",
    "CH33333333333333333333333333333333": "B.A. Baracus",
    "CH44444444444444444444444444444444": "H.M. \"Howling Mad\" Murdock",
    "CH55555555555555555555555555555555": "Amy Allen",
    "CH99999999999999999999999999999999": "Summed Meter (vZEV)",
}

EIC_ID = "12X-0000001112-4"
PRODUCT_ID = "8716867000030"
MEASURE_UNIT = "KWH"

SUMMED_METER_ID = "CH99999999999999999999999999999999"
INDIVIDUAL_METERS = [m for m in METERS.keys() if m != SUMMED_METER_ID]

# Base profiles: Hannibal, Face, B.A., Murdock have solar; Amy is consumer only
METER_PROFILES = {
    "CH11111111111111111111111111111111": {"prod_peak": 0.25, "cons_base": 0.10},  # Hannibal - leader, has solar
    "CH22222222222222222222222222222222": {"prod_peak": 0.20, "cons_base": 0.12},  # Face - con man, has solar
    "CH33333333333333333333333333333333": {"prod_peak": 0.30, "cons_base": 0.10},  # B.A. - strong, max solar
    "CH44444444444444444444444444444444": {"prod_peak": 0.15, "cons_base": 0.15},  # Murdock - pilot, moderate
    "CH55555555555555555555555555555555": {"prod_peak": 0.00, "cons_base": 0.18},  # Amy - reporter, no solar
}

def iso(dt: datetime) -> str:
    return dt.strftime("%Y-%m-%dT%H:%M:%SZ")

def generate_observations(start_dt: datetime, num_slots: int, base_prod: float, base_cons: float, is_summed: bool = False) -> str:
    obs = []
    for seq in range(1, num_slots + 1):
        slot_dt = start_dt + timedelta(minutes=15*(seq-1))
        slot_hour = slot_dt.hour

        if is_summed:
            prod_val = 0.0
            cons_val = 0.0
        else:
            if 6 <= slot_hour <= 20:
                hour_factor = 1.0 - abs(slot_hour - 13) / 7.0
                cloud_factor = random.uniform(0.5, 1.2)
                prod_val = base_prod * hour_factor * cloud_factor
            else:
                prod_val = 0.0

            if slot_hour in [6,7,8, 17,18,19,20]:
                cons_val = base_cons * random.uniform(1.2, 1.8)
            elif 22 <= slot_hour or slot_hour <= 5:
                cons_val = base_cons * random.uniform(0.2, 0.5)
            else:
                cons_val = base_cons * random.uniform(0.8, 1.2)

        obs.append(f"""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{prod_val:.3f}</rsm:Volume>
    </rsm:Observation>""")
    return "\n".join(obs)

def generate_consumption_observations(start_dt: datetime, num_slots: int, base_cons: float, is_summed: bool = False) -> str:
    obs = []
    for seq in range(1, num_slots + 1):
        slot_dt = start_dt + timedelta(minutes=15*(seq-1))
        slot_hour = slot_dt.hour

        if is_summed:
            cons_val = 0.0
        else:
            if slot_hour in [6,7,8, 17,18,19,20]:
                cons_val = base_cons * random.uniform(1.2, 1.8)
            elif 22 <= slot_hour or slot_hour <= 5:
                cons_val = base_cons * random.uniform(0.2, 0.5)
            else:
                cons_val = base_cons * random.uniform(0.8, 1.2)

        obs.append(f"""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{cons_val:.3f}</rsm:Volume>
    </rsm:Observation>""")
    return "\n".join(obs)

def generate_file(start_dt: datetime, end_dt: datetime, output_path: str):
    creation_dt = datetime.now()
    doc_id = uuid.uuid4().hex
    report_start = iso(start_dt)
    report_end = iso(end_dt)
    num_slots = int((end_dt - start_dt).total_seconds() / 900)

    all_prod_data = {}
    all_cons_data = {}

    for meter_id in INDIVIDUAL_METERS:
        profile = METER_PROFILES[meter_id]
        base_prod = profile["prod_peak"]
        base_cons = profile["cons_base"]

        prod_obs = []
        cons_obs = []
        for seq in range(1, num_slots + 1):
            slot_dt = start_dt + timedelta(minutes=15*(seq-1))
            slot_hour = slot_dt.hour

            if 6 <= slot_hour <= 20:
                hour_factor = 1.0 - abs(slot_hour - 13) / 7.0
                cloud_factor = random.uniform(0.5, 1.2)
                prod_val = round(base_prod * hour_factor * cloud_factor, 3)
            else:
                prod_val = 0.0
            prod_obs.append(prod_val)

            if slot_hour in [6,7,8, 17,18,19,20]:
                cons_val = round(base_cons * random.uniform(1.2, 1.8), 3)
            elif 22 <= slot_hour or slot_hour <= 5:
                cons_val = round(base_cons * random.uniform(0.2, 0.5), 3)
            else:
                cons_val = round(base_cons * random.uniform(0.8, 1.2), 3)
            cons_obs.append(cons_val)

        all_prod_data[meter_id] = prod_obs
        all_cons_data[meter_id] = cons_obs

    # Summed meter = NET community values (not sum of all prod + sum of all cons)
    # For each interval: if total_prod > total_cons -> net production (feed-in)
    #                     else -> net consumption (grid draw).
    # Sum the ALREADY-ROUNDED individual values so the milli-Wh conversion in
    # the C++ parser (val * 1000, rounded) matches exactly: round(sum(x)) == sum(round(x))
    # when every x already sits on a 3-decimal grid.
    total_prod_per_slot = [sum(all_prod_data[m][i] for m in INDIVIDUAL_METERS) for i in range(num_slots)]
    total_cons_per_slot = [sum(all_cons_data[m][i] for m in INDIVIDUAL_METERS) for i in range(num_slots)]

    summed_prod = [round(max(0.0, total_prod_per_slot[i] - total_cons_per_slot[i]), 3) for i in range(num_slots)]
    summed_cons = [round(max(0.0, total_cons_per_slot[i] - total_prod_per_slot[i]), 3) for i in range(num_slots)]

    metering_blocks = []

    for meter_id in INDIVIDUAL_METERS:
        prod_obs = []
        for seq in range(1, num_slots + 1):
            prod_obs.append(f"""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{all_prod_data[meter_id][seq-1]:.3f}</rsm:Volume>
    </rsm:Observation>""")
        prod_obs_text = "\n".join(prod_obs)

        cons_obs = []
        for seq in range(1, num_slots + 1):
            cons_obs.append(f"""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{all_cons_data[meter_id][seq-1]:.3f}</rsm:Volume>
    </rsm:Observation>""")
        cons_obs_text = "\n".join(cons_obs)

        metering_blocks.append(f"""  <rsm:MeteringData>
    <rsm:DocumentID>{uuid.uuid4().hex}</rsm:DocumentID>
    <rsm:Interval>
      <rsm:StartDateTime>{iso(start_dt)}</rsm:StartDateTime>
      <rsm:EndDateTime>{iso(end_dt)}</rsm:EndDateTime>
    </rsm:Interval>
    <rsm:Resolution>
      <rsm:Resolution>15</rsm:Resolution>
      <rsm:Unit>MIN</rsm:Unit>
    </rsm:Resolution>
    <rsm:ProductionMeteringPoint>
      <rsm:VSENationalID schemeID="VSE" schemeAgencyID="260">{meter_id}</rsm:VSENationalID>
    </rsm:ProductionMeteringPoint>
    <rsm:Product>
      <rsm:ID schemeAgencyID="9">{PRODUCT_ID}</rsm:ID>
      <rsm:MeasureUnit>{MEASURE_UNIT}</rsm:MeasureUnit>
    </rsm:Product>
{prod_obs_text}
  </rsm:MeteringData>""")

        metering_blocks.append(f"""  <rsm:MeteringData>
    <rsm:DocumentID>{uuid.uuid4().hex}</rsm:DocumentID>
    <rsm:Interval>
      <rsm:StartDateTime>{iso(start_dt)}</rsm:StartDateTime>
      <rsm:EndDateTime>{iso(end_dt)}</rsm:EndDateTime>
    </rsm:Interval>
    <rsm:Resolution>
      <rsm:Resolution>15</rsm:Resolution>
      <rsm:Unit>MIN</rsm:Unit>
    </rsm:Resolution>
    <rsm:ConsumptionMeteringPoint>
      <rsm:VSENationalID schemeID="VSE" schemeAgencyID="260">{meter_id}</rsm:VSENationalID>
    </rsm:ConsumptionMeteringPoint>
    <rsm:Product>
      <rsm:ID schemeAgencyID="9">{PRODUCT_ID}</rsm:ID>
      <rsm:MeasureUnit>{MEASURE_UNIT}</rsm:MeasureUnit>
    </rsm:Product>
{cons_obs_text}
  </rsm:MeteringData>""")

    prod_obs = []
    for seq in range(1, num_slots + 1):
        prod_obs.append(f"""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{summed_prod[seq-1]:.3f}</rsm:Volume>
    </rsm:Observation>""")
    prod_obs_text = "\n".join(prod_obs)

    cons_obs = []
    for seq in range(1, num_slots + 1):
        cons_obs.append(f"""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{summed_cons[seq-1]:.3f}</rsm:Volume>
    </rsm:Observation>""")
    cons_obs_text = "\n".join(cons_obs)

    metering_blocks.append(f"""  <rsm:MeteringData>
    <rsm:DocumentID>{uuid.uuid4().hex}</rsm:DocumentID>
    <rsm:Interval>
      <rsm:StartDateTime>{iso(start_dt)}</rsm:StartDateTime>
      <rsm:EndDateTime>{iso(end_dt)}</rsm:EndDateTime>
    </rsm:Interval>
    <rsm:Resolution>
      <rsm:Resolution>15</rsm:Resolution>
      <rsm:Unit>MIN</rsm:Unit>
    </rsm:Resolution>
    <rsm:ProductionMeteringPoint>
      <rsm:VSENationalID schemeID="VSE" schemeAgencyID="260">{SUMMED_METER_ID}</rsm:VSENationalID>
    </rsm:ProductionMeteringPoint>
    <rsm:Product>
      <rsm:ID schemeAgencyID="9">{PRODUCT_ID}</rsm:ID>
      <rsm:MeasureUnit>{MEASURE_UNIT}</rsm:MeasureUnit>
    </rsm:Product>
{prod_obs_text}
  </rsm:MeteringData>""")

    metering_blocks.append(f"""  <rsm:MeteringData>
    <rsm:DocumentID>{uuid.uuid4().hex}</rsm:DocumentID>
    <rsm:Interval>
      <rsm:StartDateTime>{iso(start_dt)}</rsm:StartDateTime>
      <rsm:EndDateTime>{iso(end_dt)}</rsm:EndDateTime>
    </rsm:Interval>
    <rsm:Resolution>
      <rsm:Resolution>15</rsm:Resolution>
      <rsm:Unit>MIN</rsm:Unit>
    </rsm:Resolution>
    <rsm:ConsumptionMeteringPoint>
      <rsm:VSENationalID schemeID="VSE" schemeAgencyID="260">{SUMMED_METER_ID}</rsm:VSENationalID>
    </rsm:ConsumptionMeteringPoint>
    <rsm:Product>
      <rsm:ID schemeAgencyID="9">{PRODUCT_ID}</rsm:ID>
      <rsm:MeasureUnit>{MEASURE_UNIT}</rsm:MeasureUnit>
    </rsm:Product>
{cons_obs_text}
  </rsm:MeteringData>""")

    xml = f"""<?xml version="1.0" encoding="utf-8"?>
<rsm:ValidatedMeteredData_15 xmlns:xsd="http://www.w3.org/2001/XMLSchema" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns="http://www.strom.ch" xsi:schemaLocation="http://www.strom.ch ValidatedMeteredData_1p5.xsd" xmlns:rsm="http://www.strom.ch">
  <rsm:ValidatedMeteredData_HeaderInformation>
    <rsm:HeaderVersion>1.0</rsm:HeaderVersion>
    <rsm:Sender>
      <rsm:ID>
        <rsm:EICID schemeAgencyID="305">{EIC_ID}</rsm:EICID>
      </rsm:ID>
      <rsm:Role>MDR</rsm:Role>
    </rsm:Sender>
    <rsm:Receiver>
      <rsm:ID>
        <rsm:EICID schemeAgencyID="305">{EIC_ID}</rsm:EICID>
      </rsm:ID>
      <rsm:Role>DEA</rsm:Role>
    </rsm:Receiver>
    <rsm:InstanceDocument>
      <rsm:DictionaryAgencyID>260</rsm:DictionaryAgencyID>
      <rsm:VersionID listAgencyID="260">2007B</rsm:VersionID>
      <rsm:DocumentID>{doc_id}</rsm:DocumentID>
      <rsm:DocumentType listAgencyID="260">
        <rsm:ebIXCode>E66</rsm:ebIXCode>
      </rsm:DocumentType>
      <rsm:Creation>{iso(creation_dt)}</rsm:Creation>
      <rsm:Status>9</rsm:Status>
    </rsm:InstanceDocument>
    <rsm:BusinessScopeProcess>
      <rsm:BusinessReasonType codeListAgency="260">
        <rsm:ebIXCode>E88</rsm:ebIXCode>
      </rsm:BusinessReasonType>
      <rsm:BusinessDomainType listAgencyID="260">E02</rsm:BusinessDomainType>
      <rsm:BusinessSectorType>23</rsm:BusinessSectorType>
      <rsm:ReportPeriod>
        <rsm:StartDateTime>{report_start}</rsm:StartDateTime>
        <rsm:EndDateTime>{report_end}</rsm:EndDateTime>
      </rsm:ReportPeriod>
      <rsm:BusinessService>
        <rsm:ServiceTransaction isIntelligibleCheckRequired="true" />
      </rsm:BusinessService>
    </rsm:BusinessScopeProcess>
  </rsm:ValidatedMeteredData_HeaderInformation>
{"\n".join(metering_blocks)}
</rsm:ValidatedMeteredData_15>
"""
    with open(output_path, "w") as f:
        f.write(xml)
    print(f"Generated {output_path}")

def generate_test_config():
    import json
    import os
    config = {
        "summed_meter_id": SUMMED_METER_ID,
        "grid_consumption_rate": 0.3223,
        "internal_rate": 0.201,
        "grid_feedin_rate": 0.082,
        "monthly_fee": 6.0,
        "vzev_share_fee": 3.1,
        "billing_cost": 3.0,
        "creditor_name": "Hannibal Smith",
        "creditor_street": "Van Buren Street",
        "creditor_house": "5",
        "creditor_postcode": "90210",
        "creditor_city": "Los Angeles",
        "creditor_country": "US",
        "creditor_iban": "CH00 0000 0000 0000 0000 0",
        "meters": [
            {"id": "CH11111111111111111111111111111111", "name": "John Hannibal Smith", "address": "Van Buren Street 5", "address_line2": "90210 Los Angeles"},
            {"id": "CH22222222222222222222222222222222", "name": "Templeton Faceman Peck", "address": "Sunset Boulevard 123", "address_line2": "90210 Los Angeles"},
            {"id": "CH33333333333333333333333333333333", "name": "B.A. Baracus", "address": "Tough Guy Lane 7", "address_line2": "90210 Los Angeles"},
            {"id": "CH44444444444444444444444444444444", "name": "H.M. Howling Mad Murdock", "address": "VA Hospital Way 1", "address_line2": "90210 Los Angeles"},
            {"id": "CH55555555555555555555555555555555", "name": "Amy Allen", "address": "Reporter Row 42", "address_line2": "90210 Los Angeles"}
        ]
    }
    test_dir = os.path.join(os.path.dirname(__file__), "test", "data")
    os.makedirs(test_dir, exist_ok=True)
    with open(os.path.join(test_dir, "test_billing.json"), "w") as f:
        json.dump(config, f, indent=2)
    print("Generated test/data/test_billing.json")

    leg_config = {
        "billing_model": "leg",
        "grid_consumption_rate": 0.3203,
        "grid_feedin_rate": 0.06,
        "leg_draw_rate": 0.3203,
        "leg_feedin_rate": 0.30,
        "monthly_fee": 6.0,
        "vzev_share_fee": 2.0,
        "billing_cost": 3.0,
        "creditor_name": "Hannibal Smith",
        "creditor_street": "Van Buren Street",
        "creditor_house": "5",
        "creditor_postcode": "90210",
        "creditor_city": "Los Angeles",
        "creditor_country": "US",
        "creditor_iban": "CH00 0000 0000 0000 0000 0",
        "meters": [
            {"id": "CH11111111111111111111111111111111", "name": "John Hannibal Smith", "address": "Van Buren Street 5", "address_line2": "90210 Los Angeles"},
            {"id": "CH22222222222222222222222222222222", "name": "Templeton Faceman Peck", "address": "Sunset Boulevard 123", "address_line2": "90210 Los Angeles"},
            {"id": "CH33333333333333333333333333333333", "name": "B.A. Baracus", "address": "Tough Guy Lane 7", "address_line2": "90210 Los Angeles"},
            {"id": "CH44444444444444444444444444444444", "name": "H.M. Howling Mad Murdock", "address": "VA Hospital Way 1", "address_line2": "90210 Los Angeles"},
            {"id": "CH55555555555555555555555555555555", "name": "Amy Allen", "address": "Reporter Row 42", "address_line2": "90210 Los Angeles"}
        ]
    }
    with open(os.path.join(test_dir, "test_leg_config.json"), "w") as f:
        json.dump(leg_config, f, indent=2)
    print("Generated test/data/test_leg_config.json")

if __name__ == "__main__":
    import os
    test_dir = os.path.join(os.path.dirname(__file__), "test", "data")
    os.makedirs(test_dir, exist_ok=True)

    base = datetime(2026, 7, 1, 22, 0, 0)

    for i in range(3):
        start = base + timedelta(days=i*5)
        end = start + timedelta(days=5)
        fname = f"{start.strftime('%Y%m%d')}_{start.strftime('%H%M%S')}_{EIC_ID}_E66_{EIC_ID}_{random.randint(100000000, 999999999)}.xml"
        generate_file(start, end, os.path.join(test_dir, fname))

    generate_test_config()
    print(f"\nGenerated 3 test files + configs in {test_dir}/")