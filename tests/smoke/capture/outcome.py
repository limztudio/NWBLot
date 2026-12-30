import sys

LIT_TIMEOUT = "--timeout"
SKIP_EXIT_CODE = 77
STRICT_LOG_FAILURE_MESSAGES = ("[WARNING]", "[CRITICAL WARNING]", "[ASSERT]", "[ERROR]", "[FATAL]", "VUID-", "Validation Error", "failed to resolve shader",)


class SmokePrerequisiteError(Exception):
    pass


class WindowsDesktopUnavailableError(SmokePrerequisiteError):
    pass


class DedicatedComputeUnavailableError(SmokePrerequisiteError):
    pass


class SmokeTestError(Exception):
    pass


def write_status(message):
    print(message, file=sys.stderr, flush=True)


def run_smoke_main(argv, parse_args, run, *, default_timeout=None, output_stream=None, failure_types=(SmokeTestError, OSError, ValueError, TimeoutError)):
    if default_timeout is not None and not any(argument == LIT_TIMEOUT or argument.startswith("--timeout=") for argument in argv):
        argv = [*argv, LIT_TIMEOUT, str(default_timeout)]
    args = parse_args(argv)
    try:
        return run(args)
    except SmokePrerequisiteError as error:
        print(f"SKIP: {error}", file=output_stream, flush=True)
        return SKIP_EXIT_CODE
    except failure_types as error:
        print(f"FAIL: {error}", file=output_stream, flush=True)
        return 1
