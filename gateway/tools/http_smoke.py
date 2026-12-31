#!/usr/bin/env python3
import urllib.error
import urllib.request


def request(method, url, data=None):
    req = urllib.request.Request(url, data=data, method=method)
    if data is not None:
        req.add_header("Content-Type", "application/x-www-form-urlencoded")
    try:
        with urllib.request.urlopen(req, timeout=3) as response:
            print("STATUS", response.status)
            print(response.read().decode(), end="")
    except urllib.error.HTTPError as error:
        print("STATUS", error.code)
        print(error.read().decode(), end="")
    except urllib.error.URLError as error:
        print("CONNECT-FAILED", error)
        raise SystemExit(2)


if __name__ == "__main__":
    request(
        "POST",
        "http://127.0.0.1:18080/ingest",
        b"source=http.sensor&metric=temperature&value=26.5",
    )
    request("GET", "http://127.0.0.1:18080/health")