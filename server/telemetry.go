package main

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"log"
	"net/http"
	"strings"
	"time"

	"go.opentelemetry.io/otel"
	"go.opentelemetry.io/otel/exporters/otlp/otlptrace/otlptracehttp"
	"go.opentelemetry.io/otel/sdk/resource"
	sdktrace "go.opentelemetry.io/otel/sdk/trace"
	semconv "go.opentelemetry.io/otel/semconv/v1.26.0"
	"go.opentelemetry.io/otel/trace"
)

const serviceName = "arduino-sensor-server"

func initTracer(ctx context.Context, tracesURL string) (func(context.Context) error, error) {
	exporter, err := otlptracehttp.New(ctx,
		otlptracehttp.WithEndpointURL(tracesURL),
		otlptracehttp.WithInsecure(),
	)
	if err != nil {
		return nil, fmt.Errorf("failed to create OTLP exporter: %w", err)
	}

	res, err := resource.New(ctx,
		resource.WithAttributes(
			semconv.ServiceName(serviceName),
		),
	)
	if err != nil {
		return nil, fmt.Errorf("failed to create OTel resource: %w", err)
	}

	tp := sdktrace.NewTracerProvider(
		sdktrace.WithBatcher(exporter),
		sdktrace.WithResource(res),
	)
	otel.SetTracerProvider(tp)
	return tp.Shutdown, nil
}

type LogClient struct {
	endpoint string
	client   *http.Client
	ch       chan []byte
}

func newLogClient(baseURL string) *LogClient {
	clean := strings.TrimRight(baseURL, "/")
	lc := &LogClient{
		endpoint: clean + "/insert/jsonline?_stream_fields=service,level&_msg_field=_msg&_time_field=_time",
		client:   &http.Client{Timeout: 3 * time.Second},
		ch:       make(chan []byte, 256),
	}
	go lc.worker()
	return lc
}

func (l *LogClient) worker() {
	for payload := range l.ch {
		req, err := http.NewRequest(http.MethodPost, l.endpoint, bytes.NewReader(payload))
		if err != nil {
			continue
		}
		req.Header.Set("Content-Type", "application/stream+json")

		resp, err := l.client.Do(req)
		if err != nil {
			continue
		}
		resp.Body.Close()
	}
}

func (l *LogClient) Close() {
	close(l.ch)
}

func (l *LogClient) Log(ctx context.Context, level, msg string, fields map[string]any) {
	entry := map[string]any{
		"_time":   time.Now().UTC().Format(time.RFC3339Nano),
		"_msg":    msg,
		"service": serviceName,
		"level":   level,
	}

	if spanCtx := trace.SpanContextFromContext(ctx); spanCtx.IsValid() {
		entry["trace_id"] = spanCtx.TraceID().String()
		entry["span_id"] = spanCtx.SpanID().String()
	}

	for k, v := range fields {
		entry[k] = v
	}

	log.Printf("[%s] %s", strings.ToUpper(level), msg)

	data, err := json.Marshal(entry)
	if err != nil {
		return
	}
	data = append(data, '\n')

	select {
	case l.ch <- data:
	default:
		// Never block API requests if VictoriaLogs is unavailable.
	}
}
