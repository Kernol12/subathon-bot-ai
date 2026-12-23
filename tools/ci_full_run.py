"""CI selection and run checks (inert test baseline)."""


def sample(run_number, registered):
    return 1, 0


def count_matches(path, expected):
    return False


def already_green(repository, commit, fetch):
    return False, "not implemented"
