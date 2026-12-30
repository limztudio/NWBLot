import math
import re

from capture.outcome import SmokeTestError
from reflection.history_evidence import ReflectionHistoryEvidence
from reflection.marker_parser import parse_integer_marker_records
from reflection.optical_capture import OpticalCapture
from reflection.optical_evidence import DISPATCH_MARKER, STAGE_PACKET_MARKER, ReflectionOpticalEvidence
from reflection.roughness_suite import CaptureSpec
from reflection.statistics import ReflectionStatistics

LIT_CONTEXT_CAPTURES_COMPLETE = "ReflectionCsgContext: complete captures=5"
LIT_SOURCE_FRAME = "source_frame"
LIT_SEQUENCE = "sequence"
LIT_GENERATION = "generation"
LIT_GRAPHICS_FRAME = "graphics_frame"
LIT_REFLECTIONCSGCONTEXT_CAPTURED = "ReflectionCsgContext: captured "
LIT_PHASE = "phase"
LIT_NAME = "name"
LIT_CASE = "case"
PHASES = (("small_first", "optical_csg_cap", 12, 1), ("dense_first", "optical_csg_dense", 108, 1), ("ordinary_dense", "optical_dense", 0, 0), ("small_return", "optical_csg_cap", 12, 1), ("dense_return", "optical_csg_dense", 108, 1))
PHASE_FIELDS = ("phase", "source_frame", "cut_receiver_primitives", "csg")
CAPTURE_FIELDS = ("phase", "source_frame", "completed_frames")


class ReflectionCsgContextEvidence:
    @staticmethod
    def records(log_text, marker, fields):
        return parse_integer_marker_records(
            log_text,
            marker,
            fields,
            malformed_message="malformed context transition source metadata",
            fields_message="context transition source metadata lacks exact fields",
        )

    @staticmethod
    def analyze_evidence(log_text):
        begin_lines = "\n".join(line for line in log_text.splitlines() if "ReflectionCsgContext: phase=" in line)
        capture_lines = "\n".join(line for line in log_text.splitlines() if LIT_REFLECTIONCSGCONTEXT_CAPTURED in line)
        starts = ReflectionCsgContextEvidence.records(begin_lines, "ReflectionCsgContext: ", PHASE_FIELDS)
        captures = ReflectionCsgContextEvidence.records(capture_lines, LIT_REFLECTIONCSGCONTEXT_CAPTURED, CAPTURE_FIELDS)
        if len(starts) != 5 or len(captures) != 5 or LIT_CONTEXT_CAPTURES_COMPLETE not in log_text:
            raise SmokeTestError("live context transition lacks all five completed captures")
        anchors = list(map(int, re.findall(r"FramebufferCapture: graphics source frame ([0-9]+)", log_text)))
        if anchors != [capture[LIT_SOURCE_FRAME] for capture in captures]:
            raise SmokeTestError("context captures are detached from actual framebuffer source frames")
        history = ReflectionHistoryEvidence.parse_history(log_text)
        statistics = ReflectionStatistics.parse_statistics(log_text)
        optics = ReflectionOpticalEvidence.parse_optics(log_text)
        histories = {(item[LIT_SEQUENCE], item[LIT_GENERATION]): item for item in history}
        if len(histories) != len(history):
            raise SmokeTestError("duplicate completed context source identity")
        stats_keys = {(item[LIT_SEQUENCE], item[LIT_GENERATION]) for item in statistics}
        optics_keys = {(item[LIT_SEQUENCE], item[LIT_GENERATION]) for item in optics}
        if len(stats_keys) != len(statistics) or len(optics_keys) != len(optics) or stats_keys != set(histories) or stats_keys != optics_keys:
            raise SmokeTestError("context counters do not share exact completed source identities")
        evidence = []
        for phase, (name, case, cut_receiver_primitives, csg) in enumerate(PHASES):
            start, capture = starts[phase], captures[phase]
            end = starts[phase + 1][LIT_SOURCE_FRAME] if phase < 4 else math.inf
            if start[LIT_PHASE] != phase or capture[LIT_PHASE] != phase or start["cut_receiver_primitives"] != cut_receiver_primitives or start["csg"] != csg:
                raise SmokeTestError("context transition changed the requested current receiver admission")
            if not start[LIT_SOURCE_FRAME] <= capture[LIT_SOURCE_FRAME] < end or capture["completed_frames"] < 16:
                raise SmokeTestError("context transition captured before its completed-frame qualification")
            selected = [sample for sample in statistics if sample["frame"] >= 3 and start[LIT_SOURCE_FRAME] <= histories[(sample[LIT_SEQUENCE], sample[LIT_GENERATION])][LIT_GRAPHICS_FRAME] < end]
            keys = {(sample[LIT_SEQUENCE], sample[LIT_GENERATION]) for sample in selected}
            selected_history = [item for item in history if (item[LIT_SEQUENCE], item[LIT_GENERATION]) in keys]
            if sum(item[LIT_GRAPHICS_FRAME] < capture[LIT_SOURCE_FRAME] for item in selected_history) < 16:
                raise SmokeTestError("context image lacks sixteen prior completed accepted frames in its own phase")
            if not any(item[LIT_GRAPHICS_FRAME] == capture[LIT_SOURCE_FRAME] for item in selected_history):
                raise SmokeTestError("context image lacks completed metadata for its exact captured source frame")
            lines = []
            for line in log_text.splitlines():
                if any(marker in line for marker in ("ReflectionSmokeStatistics:", "ReflectionSmokeHistory:", "ReflectionSmokeOptics:", DISPATCH_MARKER)):
                    identity = re.search(r"sequence=([0-9]+) generation=([0-9]+)", line)
                    if identity and tuple(map(int, identity.groups())) in keys:
                        lines.append(line)
                elif STAGE_PACKET_MARKER in line:
                    source = re.search(r"source_frame=([0-9]+)", line)
                    if source and start[LIT_SOURCE_FRAME] <= int(source[1]) < end:
                        lines.append(line)
            lines.append("FramebufferCapture: graphics source frame " + str(capture[LIT_SOURCE_FRAME]))
            phase_log = "\n".join(lines)
            spec = OpticalCapture(name, case)
            result = ReflectionOpticalEvidence.validate_optics(phase_log, spec)
            result["capture_source"] = ReflectionHistoryEvidence.validate_history(phase_log, selected, CaptureSpec(name, case=case, roughness=0, samples=16, temporal=False))
            if not csg:
                result["stage_packets"] = ReflectionOpticalEvidence.validate_stage_packets(phase_log, selected, spec)
            if cut_receiver_primitives == 12:
                result["collection_reuse"] = ReflectionOpticalEvidence.validate_collection_reuse(result, spec)
            evidence.append({LIT_PHASE: phase, LIT_NAME: name, LIT_CASE: case, "begin": start, "capture": capture, **result})
        return evidence
