"""One line about the JUnit report that ctest writes: how many tests passed. Fails when there is no readable report."""
import sys
import xml.etree.ElementTree


def summary(path):
    suite = xml.etree.ElementTree.parse(path).getroot()
    if suite.tag != "testsuite":
        raise ValueError(f"not a report of ctest: its root is <{suite.tag}>")
    # Only numbers leave this script: a report may come from the pull request of a stranger.
    total, failures, skipped, disabled = (int(suite.attrib[name]) for name in ("tests", "failures", "skipped", "disabled"))
    status = "passing" if total and not failures else "failing"
    line = f"{total - failures - skipped - disabled}/{total} tests {status}"
    return f"{line}, {skipped + disabled} not run" if skipped + disabled else line


if __name__ == "__main__":
    print(summary(sys.argv[1]))
