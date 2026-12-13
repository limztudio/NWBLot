import re

from window_capture_smoke import SmokeFailure


def parse_integer_marker_records(
    log_text,
    marker,
    expected_fields,
    *,
    malformed_message,
    fields_message,
    empty_message=None,
):
    expected_set = set(expected_fields)
    records = []
    for line in log_text.splitlines():
        if marker not in line:
            continue
        record = {}
        for field in line.split(marker, 1)[1].split():
            match = re.fullmatch(r"([a-z_]+)=([0-9]+)", field)
            if not match or match[1] in record:
                raise SmokeFailure(malformed_message)
            record[match[1]] = int(match[2])
        if set(record) != expected_set:
            raise SmokeFailure(fields_message)
        records.append(record)
    if empty_message is not None and not records:
        raise SmokeFailure(empty_message)
    return records
