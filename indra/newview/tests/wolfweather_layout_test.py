"""Guard filename-loaded Weather controls against inherited bottom-left layout."""
from pathlib import Path
import xml.etree.ElementTree as ET


def verify(xui):
    panel = ET.parse(xui / "panel_weather_controls.xml").getroot()
    # LLPanel::initPanelXML creates external children before initializing parent layout.
    # LLView::applyXUILayout inherits that empty layout unless the child specifies it.
    positioned = [e for e in panel.iter() if e is not panel and any(
        key in e.attrib for key in ("top", "top_pad", "top_delta", "left", "left_pad"))]
    bad = [e.get("name") for e in positioned if e.get("layout") != "topleft"]
    assert not bad, f"External children inherit uninitialized layout: {bad}"
    ladder = panel.find("radio_group")
    # Without explicit height applyXUILayout falls back to 10px; radio icons are 13px.
    rows = ladder.findall("radio_item")
    assert all(int(row.get("height", "0")) >= 16 for row in rows)
    assert sum(int(row.get("height")) + int(row.get("top_pad")) for row in rows) <= int(ladder.get("height"))
    land = ET.parse(xui / "floater_about_land.xml").getroot()
    water = land.find(".//panel[@name='land_water_panel']")
    assert water is not None, "About Land Water tab missing"
    assert water.find(".//button[@name='land_open_wave_painter']") is not None
    expected_presets = {
        "off", "lightsnow", "snowfall", "heavysnow", "blizzard",
        "drizzle", "steady", "downpour", "thunderstorm",
        "thickfog", "sandstorm", "aurorastorm", "clear",
    }
    menus = ET.parse(xui / "menu_viewer.xml").getroot()
    for menu_name in ("WorldRegionWeatherMenu", "WolfWorldRegionWeatherMenu", "WolfSkyRegionWeatherMenu"):
        menu = menus.find(f".//menu[@name='{menu_name}']")
        assert menu is not None, f"Region Weather menu missing: {menu_name}"
        found = set()
        for item in menu.findall("menu_item_check"):
            on_click = item.find("menu_item_check.on_click")
            on_check = item.find("menu_item_check.on_check")
            on_enable = item.find("menu_item_check.on_enable")
            on_visible = item.find("menu_item_check.on_visible")
            assert on_click is not None and on_click.get("function") == "WolfRegionWeather.SetPreset"
            assert on_check is not None and on_check.get("function") == "WolfRegionWeather.IsPreset"
            assert on_enable is not None and on_enable.get("function") == "WolfRegionWeather.CanManage"
            assert on_visible is not None and on_visible.get("function") == "WolfGrid.IsOnWolfTerritories"
            found.add(on_click.get("parameter"))
        assert found == expected_presets, f"{menu_name} presets mismatch: {found ^ expected_presets}"
    print(f"PASS: {len(positioned)} explicit Weather layouts, radio spacing, Water entry and 3 Region Weather menus")


if __name__ == "__main__":
    verify(Path(__file__).resolve().parents[1] / "skins/default/xui/en")
