"""The laptop's name, warranty info and the cheap status."""
from conftest import w


def test_warranty_info_is_user_supplied(client):
    assert client.get("/api/system").get_json()["warranty"] is None   # nothing hard-coded
    assert client.post("/api/system/warranty", json={"end": "next year"}).status_code == 400
    assert client.post("/api/system/warranty", json={"territory": "x"}).status_code == 400
    d = client.post("/api/system/warranty", json={"start": "2025-01-01", "end": "2027-01-01",
                                                  "territory": "International"}).get_json()
    assert d["warranty"] == {"start": "2025-01-01", "end": "2027-01-01", "territory": "International", "note": None}
    assert client.post("/api/system/warranty", json={"clear": True}).get_json()["warranty"] is None


def test_device_name_from_dmi(client):
    from coolpilot.hw.device import device_name
    cases = [
        ("ASUSTeK COMPUTER INC.", "ASUS TUF Gaming A15 FA507NVR_FA507NVR", "", "ASUS TUF Gaming A15 FA507NVR"),
        ("ASUSTeK COMPUTER INC.", "ROG Zephyrus G14 GA402RJ_GA402RJ", "", "ASUS ROG Zephyrus G14 GA402RJ"),
        ("LENOVO", "82JU", "Legion 5 15ACH6H", "Lenovo Legion 5 15ACH6H"),
        ("Dell Inc.", "XPS 13 9310", "", "Dell XPS 13 9310"),
        ("HP", "HP Victus by HP Laptop 16-d0xxx", "", "HP Victus by HP Laptop 16-d0xxx"),
        ("Micro-Star International Co., Ltd.", "Katana GF66 11UE", "", "MSI Katana GF66 11UE"),
        ("To be filled by O.E.M.", "System Product Name", "", "This laptop"),
        ("", "", "", "This laptop"),
    ]
    for vendor, product, version, want in cases:
        w("sys/class/dmi/id/sys_vendor", vendor)
        w("sys/class/dmi/id/product_name", product)
        w("sys/class/dmi/id/product_version", version)
        assert device_name() == want, (vendor, product)
    assert client.get("/api/system").get_json()["device"] == "This laptop"


def test_status_is_cheap_and_complete(client):
    s = client.get("/api/status").get_json()
    assert s["device"] == "ASUS TUF Gaming A15 FA507NVR" and s["profile"] == "balanced"
    assert s["cpu_temp"] == 55.0 and s["fans"] == [2800, 2700] and s["battery"] == 77
    assert s["stability"] is False and s["full_once"] is False and s["charge_limit"] == 100
