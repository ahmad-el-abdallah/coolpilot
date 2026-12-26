"""Pulling with the login Docker keeps in ~/.docker/config.json (or $DOCKER_CONFIG/config.json): which registry gets which login."""
import base64
import json
import os
import tempfile

from faketree import CONF, engine_image as image, engine_requests, fake_engine

CONFIG_DIR = tempfile.mkdtemp(prefix="coolpilot-contract-dockerconfig-")
ENV = {"DOCKER_CONFIG": CONFIG_DIR}      # the service reads this folder first; ~/.docker is the fallback (HOME is CONF)
# Each test starts its own service: the Docker library keeps the first login file it read for as long as it runs, and this service reads it again for every pull.


def _login(user, password):
    return {"auth": base64.b64encode(f"{user}:{password}".encode()).decode()}


def _write(auths, folder=None, **more):
    folder = folder or CONFIG_DIR
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, "config.json"), "w") as f:
        json.dump({"auths": auths, **more}, f)


def _pull(client, ref):
    r = client.post("/api/docker/images/pull", json={"image": ref})
    assert r.status_code == 200, r.get_json()
    create = [q for q in engine_requests(skip=()) if q["path"] == "/images/create"][-1]
    return json.loads(base64.urlsafe_b64decode(create["auth"])) if create["auth"] else None


def _registry(*refs):
    fake_engine(registry={r: image([r], seed=r) for r in refs})


def test_no_login_file_sends_no_login(start_service):
    client = start_service(ENV).client
    for name in os.listdir(CONFIG_DIR):
        os.remove(os.path.join(CONFIG_DIR, name))
    _registry("nginx:1.27")
    assert _pull(client, "nginx:1.27") is None


def test_the_docker_hub_login_goes_with_a_hub_image_whichever_way_the_file_writes_its_name(start_service):
    client = start_service(ENV).client
    for key in ("https://index.docker.io/v1/", "docker.io", "index.docker.io", "https://docker.io/v1/"):
        _write({key: _login("ann", "s3cret"), "ghcr.io": _login("other", "x")})
        _registry("nginx:1.27")
        assert _pull(start_service(ENV).client, "nginx:1.27") == {"username": "ann", "password": "s3cret", "email": None, "serveraddress": key}, key
    _write({"https://index.docker.io/v1/": _login("ann", "s3cret")})
    _registry("ann/app:2", "ubuntu:latest")
    assert _pull(client, "ann/app:2")["username"] == "ann"
    assert _pull(client, "ubuntu")["username"] == "ann"


def test_another_registry_gets_its_own_login_and_nothing_else_does(start_service):
    client = start_service(ENV).client
    _write({"https://index.docker.io/v1/": _login("ann", "hub"), "ghcr.io": _login("bob", "gh"), "localhost:5000": _login("cy", "loc"), "reg.example.com:8443": _login("di", "ex")})
    _registry("ghcr.io/org/app:1", "localhost:5000/app:2", "localhost/app:3", "reg.example.com:8443/x/y:4", "other.io/z:5")
    assert _pull(client, "ghcr.io/org/app:1") == {"username": "bob", "password": "gh", "email": None, "serveraddress": "ghcr.io"}
    assert _pull(client, "localhost:5000/app:2")["username"] == "cy"
    assert _pull(client, "reg.example.com:8443/x/y:4")["username"] == "di"
    assert _pull(client, "localhost/app:3") is None             # "localhost" alone is a registry no one logged in to
    assert _pull(client, "other.io/z:5") is None


def test_a_token_login_and_an_email_and_a_password_with_a_colon(start_service):
    client = start_service(ENV).client
    _write({"ghcr.io": {"identitytoken": "tok123", "auth": _login("x", "y")["auth"]}, "quay.io": {**_login("eve", "pa:ss:word"), "email": "eve@example.com"}})
    _registry("ghcr.io/o/a:1", "quay.io/o/b:1")
    assert _pull(client, "ghcr.io/o/a:1") == {"IdentityToken": "tok123"}
    assert _pull(client, "quay.io/o/b:1") == {"username": "eve", "password": "pa:ss:word", "email": "eve@example.com", "serveraddress": "quay.io"}


def test_a_registry_with_an_empty_entry_has_no_login_here(start_service):
    client = start_service(ENV).client
    _write({"ghcr.io": {}})          # "look in the credential store": which this service does not run
    _registry("ghcr.io/o/a:1")
    assert _pull(client, "ghcr.io/o/a:1") is None


def test_a_name_that_cannot_be_a_repository_is_refused_before_the_engine_hears_of_it(start_service):
    client = start_service(ENV).client
    _write({})
    _registry("x:1")
    code = client.post("/api/docker/images/pull", json={"image": "https://ghcr.io/o/a:1"})
    assert code.status_code == 400 and code.get_json()["error"].startswith("Docker pull failed: ") and "cannot contain a scheme" in code.get_json()["error"]
    code = client.post("/api/docker/images/pull", json={"image": "-bad.io/a:1"})
    assert code.status_code == 400 and "Cannot begin or end with a hyphen" in code.get_json()["error"]
    assert [q for q in engine_requests() if q["path"] == "/images/create"] == []


def test_the_home_folder_is_where_to_look_when_no_folder_is_named(start_service):
    client = start_service(ENV).client
    os.remove(os.path.join(CONFIG_DIR, "config.json")) if os.path.exists(os.path.join(CONFIG_DIR, "config.json")) else None
    os.makedirs(os.path.join(CONF, ".docker"), exist_ok=True)
    with open(os.path.join(CONF, ".docker", "config.json"), "w") as f:
        json.dump({"auths": {"ghcr.io": _login("home", "pw")}}, f)
    _registry("ghcr.io/o/a:1")
    assert _pull(client, "ghcr.io/o/a:1")["username"] == "home"
