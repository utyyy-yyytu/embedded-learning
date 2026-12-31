#include "http_ingest.hpp"

#include <cassert>
#include <iostream>

int main() {
    IngestReading reading;

    assert(parseIngestBody(
        "source=http.sensor&metric=temperature&value=26.5", reading));
    assert(reading.source == "http.sensor");
    assert(reading.metric == "temperature");
    assert(reading.value == 26.5);

    assert(parseIngestBody(
        "metric=humidity&value=54.25&source=http%2Esensor", reading));
    assert(reading.source == "http.sensor");
    assert(reading.metric == "humidity");
    assert(reading.value == 54.25);

    assert(parseIngestBody(
        "source=http.sensor&metric=temperature&value=-1e2&ignored=yes",
        reading));
    assert(reading.value == -100.0);

    assert(!parseIngestBody("", reading));
    assert(!parseIngestBody("source=http.sensor&metric=temperature", reading));
    assert(!parseIngestBody("source=http.sensor&value=1.0", reading));
    assert(!parseIngestBody("source=&metric=temperature&value=1.0", reading));
    assert(!parseIngestBody("source=bad%20source&metric=temperature&value=1.0",
                            reading));
    assert(!parseIngestBody("source=http.sensor&metric=temperature&value=abc",
                            reading));
    assert(!parseIngestBody("source=http.sensor&metric=temperature&value=nan",
                            reading));
    assert(!parseIngestBody("source=http.sensor&metric=temperature&value=1.0x",
                            reading));
    assert(!parseIngestBody(
        "source=http.sensor&source=second&metric=temperature&value=1.0",
        reading));

    std::cout << "http_ingest tests passed\n";
    return 0;
}