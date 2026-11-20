#!/usr/bin/env python3
# Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
# SPDX-License-Identifier: MIT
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
    "CH11111111111111111111111111111111": {"prod_peak": 0.25, "cons_base": 0.10},
    "CH22222222222222222222222222222222": {"prod_peak": 0.20, "cons_base": 0.12},
    "CH33333333333333333333333333333333": {"prod_peak": 0.30, "cons_base": 0.10},
    "CH44444444444444444444444444444444": {"prod_peak": 0.15, "cons_base": 0.15},
    "CH55555555555555555555555555555555": {"prod_peak": 0.00, "cons_base": 0.18},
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

        obs.append("""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{vol:.3f}</rsm:Volume>
    </rsm:Observation>""".format(seq=seq, vol=prod_val))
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

        obs.append("""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{vol:.3f}</rsm:Volume>
    </rsm:Observation>""".format(seq=seq, vol=cons_val))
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

    # Summed meter = NET community values
    total_prod_per_slot = [sum(all_prod_data[m][i] for m in INDIVIDUAL_METERS) for i in range(num_slots)]
    total_cons_per_slot = [sum(all_cons_data[m][i] for m in INDIVIDUAL_METERS) for i in range(num_slots)]

    summed_prod = [round(max(0.0, total_prod_per_slot[i] - total_cons_per_slot[i]), 3) for i in range(num_slots)]
    summed_cons = [round(max(0.0, total_cons_per_slot[i] - total_prod_per_slot[i]), 3) for i in range(num_slots)]

    metering_blocks = []

    for meter_id in INDIVIDUAL_METERS:
        prod_obs = []
        for seq in range(1, num_slots + 1):
            prod_obs.append("""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{vol:.3f}</rsm:Volume>
    </rsm:Observation>""".format(seq=seq, vol=all_prod_data[meter_id][seq-1]))
        prod_obs_text = "\n".join(prod_obs)

        cons_obs = []
        for seq in range(1, num_slots + 1):
            cons_obs.append("""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{vol:.3f}</rsm:Volume>
    </rsm:Observation>""".format(seq=seq, vol=all_cons_data[meter_id][seq-1]))
        cons_obs_text = "\n".join(cons_obs)

        metering_blocks.append("""  <rsm:MeteringData>
    <rsm:DocumentID>{doc_id}</rsm:DocumentID>
    <rsm:Interval>
      <rsm:StartDateTime>{start}</rsm:StartDateTime>
      <rsm:EndDateTime>{end}</rsm:EndDateTime>
    </rsm:Interval>
    <rsm:Resolution>
      <rsm:Resolution>15</rsm:Resolution>
      <rsm:Unit>MIN</rsm:Unit>
    </rsm:Resolution>
    <rsm:ProductionMeteringPoint>
      <rsm:VSENationalID schemeID="VSE" schemeAgencyID="260">{meter_id}</rsm:VSENationalID>
    </rsm:ProductionMeteringPoint>
    <rsm:Product>
      <rsm:ID schemeAgencyID="9">{product_id}</rsm:ID>
      <rsm:MeasureUnit>{unit}</rsm:MeasureUnit>
    </rsm:Product>
{prod_obs}
  </rsm:MeteringData>""".format(doc_id=uuid.uuid4().hex, start=iso(start_dt), end=iso(end_dt), meter_id=meter_id, product_id=PRODUCT_ID, unit=MEASURE_UNIT, prod_obs=prod_obs_text))

        metering_blocks.append("""  <rsm:MeteringData>
    <rsm:DocumentID>{doc_id}</rsm:DocumentID>
    <rsm:Interval>
      <rsm:StartDateTime>{start}</rsm:StartDateTime>
      <rsm:EndDateTime>{end}</rsm:EndDateTime>
    </rsm:Interval>
    <rsm:Resolution>
      <rsm:Resolution>15</rsm:Resolution>
      <rsm:Unit>MIN</rsm:Unit>
    </rsm:Resolution>
    <rsm:ConsumptionMeteringPoint>
      <rsm:VSENationalID schemeID="VSE" schemeAgencyID="260">{meter_id}</rsm:VSENationalID>
    </rsm:ConsumptionMeteringPoint>
    <rsm:Product>
      <rsm:ID schemeAgencyID="9">{product_id}</rsm:ID>
      <rsm:MeasureUnit>{unit}</rsm:MeasureUnit>
    </rsm:Product>
{cons_obs}
  </rsm:MeteringData>""".format(doc_id=uuid.uuid4().hex, start=iso(start_dt), end=iso(end_dt), meter_id=meter_id, product_id=PRODUCT_ID, unit=MEASURE_UNIT, cons_obs=cons_obs_text))

    prod_obs = []
    for seq in range(1, num_slots + 1):
        prod_obs.append("""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{vol:.3f}</rsm:Volume>
    </rsm:Observation>""".format(seq=seq, vol=summed_prod[seq-1]))
    prod_obs_text = "\n".join(prod_obs)

    cons_obs = []
    for seq in range(1, num_slots + 1):
        cons_obs.append("""    <rsm:Observation>
      <rsm:Position>
        <rsm:Sequence>{seq}</rsm:Sequence>
      </rsm:Position>
      <rsm:Volume>{vol:.3f}</rsm:Volume>
    </rsm:Observation>""".format(seq=seq, vol=summed_cons[seq-1]))
    cons_obs_text = "\n".join(cons_obs)

    metering_blocks.append("""  <rsm:MeteringData>
    <rsm:DocumentID>{doc_id}</rsm:DocumentID>
    <rsm:Interval>
      <rsm:StartDateTime>{start}</rsm:StartDateTime>
      <rsm:EndDateTime>{end}</rsm:EndDateTime>
    </rsm:Interval>
    <rsm:Resolution>
      <rsm:Resolution>15</rsm:Resolution>
      <rsm:Unit>MIN</rsm:Unit>
    </rsm:Resolution>
    <rsm:ProductionMeteringPoint>
      <rsm:VSENationalID schemeID="VSE" schemeAgencyID="260">{meter_id}</rsm:VSENationalID>
    </rsm:ProductionMeteringPoint>
    <rsm:Product>
      <rsm:ID schemeAgencyID="9">{product_id}</rsm:ID>
      <rsm:MeasureUnit>{unit}</rsm:MeasureUnit>
    </rsm:Product>
{prod_obs}
  </rsm:MeteringData>""".format(doc_id=uuid.uuid4().hex, start=iso(start_dt), end=iso(end_dt), meter_id=SUMMED_METER_ID, product_id=PRODUCT_ID, unit=MEASURE_UNIT, prod_obs=prod_obs_text))

    metering_blocks.append("""  <rsm:MeteringData>
    <rsm:DocumentID>{doc_id}</rsm:DocumentID>
    <rsm:Interval>
      <rsm:StartDateTime>{start}</rsm:StartDateTime>
      <rsm:EndDateTime>{end}</rsm:EndDateTime>
    </rsm:Interval>
    <rsm:Resolution>
      <rsm:Resolution>15</rsm:Resolution>
      <rsm:Unit>MIN</rsm:Unit>
    </rsm:Resolution>
    <rsm:ConsumptionMeteringPoint>
      <rsm:VSENationalID schemeID="VSE" schemeAgencyID="260">{meter_id}</rsm:VSENationalID>
    </rsm:ConsumptionMeteringPoint>
    <rsm:Product>
      <rsm:ID schemeAgencyID="9">{product_id}</rsm:ID>
      <rsm:MeasureUnit>{unit}</rsm:MeasureUnit>
    </rsm:Product>
{cons_obs}
  </rsm:MeteringData>""".format(doc_id=uuid.uuid4().hex, start=iso(start_dt), end=iso(end_dt), meter_id=SUMMED_METER_ID, product_id=PRODUCT_ID, unit=MEASURE_UNIT, cons_obs=cons_obs_text))

    # Build XML header
    xml = """<?xml version="1.0" encoding="utf-8"?>
<rsm:ValidatedMeteredData_15 xmlns:xsd="http://www.w3.org/2001/XMLSchema" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns="http://www.strom.ch" xsi:schemaLocation="http://www.strom.ch ValidatedMeteredData_1p5.xsd" xmlns:rsm="http://www.strom.ch">
  <rsm:ValidatedMeteredData_HeaderInformation>
    <rsm:HeaderVersion>1.0</rsm:HeaderVersion>
    <rsm:Sender>
      <rsm:ID>
        <rsm:EICID schemeAgencyID="305">{eic_id}</rsm:EICID>
      </rsm:ID>
      <rsm:Role>MDR</rsm:Role>
    </rsm:Sender>
    <rsm:Receiver>
      <rsm:ID>
        <rsm:EICID schemeAgencyID="305">{eic_id}</rsm:EICID>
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
      <rsm:Creation>{creation}</rsm:Creation>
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
{metering_blocks}
</rsm:ValidatedMeteredData_15>
""".format(eic_id=EIC_ID, doc_id=doc_id, creation=iso(creation_dt), report_start=report_start, report_end=report_end, metering_blocks="\n".join(metering_blocks))

    with open(output_path, "w") as f:
        f.write(xml)
    print("Generated {}".format(output_path))

if __name__ == "__main__":
    import os
    data_dir = os.path.join(os.path.dirname(__file__), "data")
    os.makedirs(data_dir, exist_ok=True)

    base = datetime(2026, 7, 1, 22, 0, 0)

    for i in range(3):
        start = base + timedelta(days=i*5)
        end = start + timedelta(days=5)
        fname = "{}_{}_{}_E66_{}_{}.xml".format(
            start.strftime("%Y%m%d"), start.strftime("%H%M%S"), EIC_ID, EIC_ID, random.randint(100000000, 999999999)
        )
        generate_file(start, end, os.path.join(data_dir, fname))

    print("\nGenerated 3 XML files in {}/".format(data_dir))
    print("Use billing.json and leg_config.json from repo root for configuration.")