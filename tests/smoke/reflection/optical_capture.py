from dataclasses import dataclass

from reflection.statistics import DEFAULT_RAY_BUDGET


@dataclass(frozen=True)
class OpticalCapture:
    name: str
    case: str
    queries: int = 16
    ray_budget: int = DEFAULT_RAY_BUDGET
