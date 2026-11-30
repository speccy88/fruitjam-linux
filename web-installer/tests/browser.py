"""Run with Python Playwright and Edge or Chromium. URL must include project path."""
import argparse
import hashlib
from playwright.sync_api import sync_playwright

parser = argparse.ArgumentParser()
parser.add_argument("url")
parser.add_argument("--channel", default="msedge")
parser.add_argument("--screenshot")
parser.add_argument("--release")
args = parser.parse_args()
with sync_playwright() as playwright:
    browser = playwright.chromium.launch(channel=args.channel)
    page = browser.new_page(viewport={"width": 1180, "height": 950})
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.goto(args.url)
    page.wait_for_function("!document.querySelector('#linux').disabled")
    manifest = page.evaluate("async()=> (await fetch(new URL('../../fruitjam-linux-firmware/firmware/manifest.json', document.baseURI))).json()")
    assert manifest["releaseTag"] in page.locator("#spec").inner_text()
    if args.release:
        assert manifest["releaseTag"] == args.release
    if manifest.get("radio"):
        assert manifest["radio"] in page.locator("#spec").inner_text()
    with page.expect_download() as event:
        page.locator("#uf2").click()
    data = event.value.path().read_bytes()
    assert len(data) == manifest["size"] and hashlib.sha256(data).hexdigest() == manifest["sha256"]
    if args.screenshot:
        page.screenshot(path=args.screenshot, full_page=True)
    page.evaluate("""()=>{navigator.usb.requestDevice=async()=>{throw new DOMException('cancelled','NotFoundError')}}""")
    page.locator("#linux").click()
    page.wait_for_function("document.querySelector('#status').textContent.includes('selection cancelled')")
    assert page.locator("#linux").is_enabled() and not page.locator("dialog").is_visible()
    page.locator("#c6Tab").click()
    if manifest.get("radio"):
        assert manifest["radio"] in page.locator("#radioRequirement").inner_text()
        assert manifest["radio"] == page.locator("#radio option:checked").inner_text()
    page.locator("#radio").select_option("hosted")
    assert "ESP-Hosted-MCU" in page.locator("#spec").inner_text()
    # Load the lazy coprocessor module and its bundled dependencies.
    page.evaluate("import('./installer/radio.mjs').then(m=>typeof m.programRadio)")
    radio_sizes = page.evaluate("""async()=>{
        const {bridge,radios,download}=await import('./installer/firmware.mjs');
        const {parseUF2,ARM}=await import('./installer/uf2.mjs');
        const noop=()=>{};
        const plan=parseUF2(await download(bridge,noop),ARM);
        if(plan.family!==ARM || !plan.payloadBytes) throw new Error('Unusable bridge');
        return Promise.all(Object.values(radios).map(async image=>(await download(image,noop)).length));
    }""")
    assert len(radio_sizes) == 2 and min(radio_sizes) > 0
    page.set_viewport_size({"width": 370, "height": 760})
    for target in ["rpTab", "c6Tab"]:
        page.locator("#"+target).click()
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    page.add_init_script("Object.defineProperty(navigator,'usb',{value:undefined});")
    page.reload()
    page.wait_for_selector("#support")
    assert page.locator("#linux").is_disabled() and "WebUSB" in page.locator("#support").inner_text()
    assert page.locator("#uf2").get_attribute("href")
    assert not errors, errors
    print("Desktop, mobile, firmware download, radio module and manual fallback passed:",manifest["sha256"])
