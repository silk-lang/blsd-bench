"""Optional offline Chromium smoke test. Requires Python Playwright and Chromium."""

import shutil
from pathlib import Path

from playwright.sync_api import sync_playwright

root = Path(__file__).resolve().parents[1]
with sync_playwright() as pw:
    browser = pw.chromium.launch(
        executable_path=shutil.which("chromium"), args=["--no-sandbox"]
    )
    page = browser.new_page(viewport={"width": 1440, "height": 1000}, offline=True)
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.set_content((root / "report.html").read_text())
    assert not errors, errors
    print(page.inner_text("#overview"))
    assert page.locator("#bcharts .bar").count() == 24
    assert page.locator("#echarts .bar").count() == 24
    for width in [1440, 780, 390]:
        page.set_viewport_size({"width": width, "height": 950})
        assert page.evaluate("document.documentElement.scrollWidth<=innerWidth"), width
        if (root / ".work").is_dir():
            page.screenshot(path=root / ".work" / f"overview-{width}.png")
    page.set_viewport_size({"width": 1320, "height": 950})
    for id in ["bmode", "emode", "rmode"]:
        page.locator("#" + id + " button").nth(1).click()
    page.select_option("#eview", index=2)
    page.select_option("#emetric", "rss_KiB")
    assert page.locator("#echarts .bar").count() == 48
    for metric in ["entries_s", "calls", "requested_bytes", "rss_KiB", "ns"]:
        page.select_option("#rmetric", metric)
        page.select_option("#workload", "JSON")
        assert page.locator("#rcharts .bar").count() == 6
    page.locator(".select-work").first.click()
    assert page.input_value("#workload") == "Startup"
    with page.expect_download() as dl:
        page.get_by_text("↓ build.csv", exact=True).click()
    assert Path(dl.value.path()).read_text() == (root / "results/build.csv").read_text()
    assert not errors, errors
    assert not page.evaluate(
        "document.body.innerText.match(/undefined|NaN|Infinity/)!=null"
    )
    browser.close()
    print("Offline interactions and layout checks passed.")
