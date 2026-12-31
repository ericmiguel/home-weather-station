package main

import (
	"bufio"
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"math"
	"net/http"
	"net/url"
	"sort"
	"strconv"
	"strings"
	"time"

	"go.opentelemetry.io/otel"
	"go.opentelemetry.io/otel/attribute"
	"go.opentelemetry.io/otel/codes"
)

type MetricsClient struct {
	baseURL string
	client  *http.Client
}

func newMetricsClient(baseURL string) *MetricsClient {
	return &MetricsClient{
		baseURL: strings.TrimRight(baseURL, "/"),
		client:  &http.Client{Timeout: 5 * time.Second},
	}
}

func escapePromLabel(s string) string {
	s = strings.ReplaceAll(s, `\`, `\\`)
	s = strings.ReplaceAll(s, `"`, `\"`)
	s = strings.ReplaceAll(s, "\n", `\n`)
	return s
}

func (m *MetricsClient) WriteReading(ctx context.Context, ts time.Time, d SensorData) error {
	ctx, span := otel.Tracer(serviceName).Start(ctx, "victoriametrics.write")
	defer span.End()

	span.SetAttributes(
		attribute.String("sensor.station", d.Station),
		attribute.String("sensor.ip", d.IP),
	)

	labels := fmt.Sprintf(`station="%s",ip="%s"`, escapePromLabel(d.Station), escapePromLabel(d.IP))
	tsMs := ts.UnixMilli()

	var body bytes.Buffer
	fmt.Fprintf(&body, "sensor_temp_c{%s} %.2f %d\n", labels, d.Temp, tsMs)
	fmt.Fprintf(&body, "sensor_umid_pct{%s} %d %d\n", labels, d.Umid, tsMs)
	fmt.Fprintf(&body, "sensor_press_hpa{%s} %d %d\n", labels, d.Press, tsMs)

	endpoint := m.baseURL + "/api/v1/import/prometheus"
	req, err := http.NewRequestWithContext(ctx, http.MethodPost, endpoint, &body)
	if err != nil {
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return err
	}
	req.Header.Set("Content-Type", "text/plain")

	resp, err := m.client.Do(req)
	if err != nil {
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return err
	}
	defer resp.Body.Close()

	if resp.StatusCode >= 300 {
		msg, _ := io.ReadAll(io.LimitReader(resp.Body, 512))
		err := fmt.Errorf("victoria-metrics returned HTTP %d: %s", resp.StatusCode, strings.TrimSpace(string(msg)))
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return err
	}
	return nil
}

type vmExportSeries struct {
	Metric     map[string]string `json:"metric"`
	Values     []float64         `json:"values"`
	Timestamps []int64           `json:"timestamps"`
}

func (m *MetricsClient) QueryReadings(ctx context.Context, station string, limit int, lookback time.Duration, step string) ([]SensorData, error) {
	if step != "" && step != "raw" {
		return m.queryAggregatedReadings(ctx, station, limit, lookback, step)
	}
	return m.queryRawReadings(ctx, station, limit, lookback)
}

func (m *MetricsClient) queryRawReadings(ctx context.Context, station string, limit int, lookback time.Duration) ([]SensorData, error) {
	ctx, span := otel.Tracer(serviceName).Start(ctx, "victoriametrics.query_readings")
	defer span.End()

	span.SetAttributes(
		attribute.String("sensor.station", station),
		attribute.Int("query.limit", limit),
		attribute.String("query.lookback", lookback.String()),
		attribute.String("query.step", "raw"),
	)

	selector := `{__name__=~"sensor_(temp_c|umid_pct|press_hpa)"}`
	if station != "" {
		selector = fmt.Sprintf(`{__name__=~"sensor_(temp_c|umid_pct|press_hpa)",station="%s"}`, escapePromLabel(station))
	}

	now := time.Now()
	params := url.Values{}
	params.Set("match[]", selector)
	params.Set("start", strconv.FormatInt(now.Add(-lookback).Unix(), 10))
	params.Set("end", strconv.FormatInt(now.Unix(), 10))

	endpoint := m.baseURL + "/api/v1/export?" + params.Encode()
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, endpoint, nil)
	if err != nil {
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return nil, err
	}

	resp, err := m.client.Do(req)
	if err != nil {
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return nil, err
	}
	defer resp.Body.Close()

	if resp.StatusCode >= 300 {
		msg, _ := io.ReadAll(io.LimitReader(resp.Body, 512))
		err := fmt.Errorf("victoria-metrics export returned HTTP %d: %s", resp.StatusCode, strings.TrimSpace(string(msg)))
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return nil, err
	}

	type pointKey struct {
		station string
		tsMs    int64
	}
	merged := make(map[pointKey]*SensorData)

	scanner := bufio.NewScanner(resp.Body)
	scanner.Buffer(make([]byte, 0, 64*1024), 4*1024*1024)
	for scanner.Scan() {
		line := bytes.TrimSpace(scanner.Bytes())
		if len(line) == 0 {
			continue
		}

		var series vmExportSeries
		if err := json.Unmarshal(line, &series); err != nil {
			span.RecordError(err)
			span.SetStatus(codes.Error, err.Error())
			return nil, err
		}

		metricName := series.Metric["__name__"]
		st := series.Metric["station"]
		ip := series.Metric["ip"]

		for i := range series.Timestamps {
			if i >= len(series.Values) {
				break
			}
			key := pointKey{station: st, tsMs: series.Timestamps[i]}
			item, ok := merged[key]
			if !ok {
				item = &SensorData{
					Timestamp: time.UnixMilli(key.tsMs).UTC().Format(time.RFC3339),
					Station:   st,
					IP:        ip,
				}
				merged[key] = item
			} else if item.IP == "" && ip != "" {
				item.IP = ip
			}

			switch metricName {
			case "sensor_temp_c":
				item.Temp = series.Values[i]
			case "sensor_umid_pct":
				item.Umid = int(math.Round(series.Values[i]))
			case "sensor_press_hpa":
				item.Press = int(math.Round(series.Values[i]))
			}
		}
	}
	if err := scanner.Err(); err != nil {
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return nil, err
	}

	keys := make([]pointKey, 0, len(merged))
	for k := range merged {
		keys = append(keys, k)
	}
	sort.Slice(keys, func(i, j int) bool {
		if keys[i].tsMs == keys[j].tsMs {
			return keys[i].station < keys[j].station
		}
		return keys[i].tsMs < keys[j].tsMs
	})

	result := make([]SensorData, 0, len(keys))
	for _, k := range keys {
		result = append(result, *merged[k])
	}

	if limit > 0 && len(result) > limit {
		result = result[len(result)-limit:]
	}

	span.SetAttributes(attribute.Int("query.result_count", len(result)))
	return result, nil
}

type vmQueryRangeResponse struct {
	Status string `json:"status"`
	Data   struct {
		ResultType string `json:"resultType"`
		Result     []struct {
			Metric map[string]string `json:"metric"`
			Values [][]any           `json:"values"`
		} `json:"result"`
	} `json:"data"`
	Error string `json:"error,omitempty"`
}

func (m *MetricsClient) queryAggregatedReadings(ctx context.Context, station string, limit int, lookback time.Duration, step string) ([]SensorData, error) {
	ctx, span := otel.Tracer(serviceName).Start(ctx, "victoriametrics.query_range")
	defer span.End()

	span.SetAttributes(
		attribute.String("sensor.station", station),
		attribute.Int("query.limit", limit),
		attribute.String("query.lookback", lookback.String()),
		attribute.String("query.step", step),
	)

	now := time.Now()
	start := now.Add(-lookback)

	type metricSpec struct {
		name  string
		apply func(item *SensorData, v float64)
	}

	specs := []metricSpec{
		{
			name: "sensor_temp_c",
			apply: func(item *SensorData, v float64) {
				item.Temp = math.Round(v*10) / 10
			},
		},
		{
			name: "sensor_umid_pct",
			apply: func(item *SensorData, v float64) {
				item.Umid = int(math.Round(v))
			},
		},
		{
			name: "sensor_press_hpa",
			apply: func(item *SensorData, v float64) {
				item.Press = int(math.Round(v))
			},
		},
	}

	merged := make(map[int64]*SensorData)

	for _, spec := range specs {
		var query string
		if station != "" {
			query = fmt.Sprintf(`avg_over_time(%s{station="%s"}[%s])`, spec.name, escapePromLabel(station), step)
		} else {
			query = fmt.Sprintf(`avg(avg_over_time(%s[%s]))`, spec.name, step)
		}

		params := url.Values{}
		params.Set("query", query)
		params.Set("start", strconv.FormatInt(start.Unix(), 10))
		params.Set("end", strconv.FormatInt(now.Unix(), 10))
		params.Set("step", step)

		endpoint := m.baseURL + "/api/v1/query_range?" + params.Encode()
		req, err := http.NewRequestWithContext(ctx, http.MethodGet, endpoint, nil)
		if err != nil {
			span.RecordError(err)
			span.SetStatus(codes.Error, err.Error())
			return nil, err
		}

		resp, err := m.client.Do(req)
		if err != nil {
			span.RecordError(err)
			span.SetStatus(codes.Error, err.Error())
			return nil, err
		}

		var parsed vmQueryRangeResponse
		decodeErr := json.NewDecoder(resp.Body).Decode(&parsed)
		resp.Body.Close()

		if resp.StatusCode >= 300 {
			err := fmt.Errorf("victoria-metrics query_range returned HTTP %d: %s", resp.StatusCode, parsed.Error)
			span.RecordError(err)
			span.SetStatus(codes.Error, err.Error())
			return nil, err
		}
		if decodeErr != nil {
			span.RecordError(decodeErr)
			span.SetStatus(codes.Error, decodeErr.Error())
			return nil, decodeErr
		}
		if parsed.Status != "success" {
			err := fmt.Errorf("victoria-metrics query_range failed: %s", parsed.Error)
			span.RecordError(err)
			span.SetStatus(codes.Error, err.Error())
			return nil, err
		}

		for _, series := range parsed.Data.Result {
			st := series.Metric["station"]
			if st == "" {
				if station != "" {
					st = station
				} else {
					st = "all"
				}
			}
			ip := series.Metric["ip"]

			for _, pair := range series.Values {
				if len(pair) < 2 {
					continue
				}
				tsFloat, ok := pair[0].(float64)
				if !ok {
					continue
				}
				valStr, ok := pair[1].(string)
				if !ok {
					continue
				}
				val, err := strconv.ParseFloat(valStr, 64)
				if err != nil || math.IsNaN(val) || math.IsInf(val, 0) {
					continue
				}

				tsSec := int64(tsFloat)
				item, exists := merged[tsSec]
				if !exists {
					item = &SensorData{
						Timestamp: time.Unix(tsSec, 0).UTC().Format(time.RFC3339),
						Station:   st,
						IP:        ip,
					}
					merged[tsSec] = item
				} else if item.IP == "" && ip != "" {
					item.IP = ip
				}
				spec.apply(item, val)
			}
		}
	}

	timestamps := make([]int64, 0, len(merged))
	for ts := range merged {
		timestamps = append(timestamps, ts)
	}
	sort.Slice(timestamps, func(i, j int) bool {
		return timestamps[i] < timestamps[j]
	})

	result := make([]SensorData, 0, len(timestamps))
	for _, ts := range timestamps {
		result = append(result, *merged[ts])
	}

	if limit > 0 && len(result) > limit {
		result = result[len(result)-limit:]
	}

	span.SetAttributes(attribute.Int("query.result_count", len(result)))
	return result, nil
}

type vmLabelValuesResponse struct {
	Status string   `json:"status"`
	Data   []string `json:"data"`
}

func (m *MetricsClient) QueryStations(ctx context.Context) ([]string, error) {
	ctx, span := otel.Tracer(serviceName).Start(ctx, "victoriametrics.query_stations")
	defer span.End()

	endpoint := m.baseURL + "/api/v1/label/station/values"
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, endpoint, nil)
	if err != nil {
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return nil, err
	}

	resp, err := m.client.Do(req)
	if err != nil {
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return nil, err
	}
	defer resp.Body.Close()

	if resp.StatusCode >= 300 {
		msg, _ := io.ReadAll(io.LimitReader(resp.Body, 512))
		err := fmt.Errorf("victoria-metrics labels returned HTTP %d: %s", resp.StatusCode, strings.TrimSpace(string(msg)))
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return nil, err
	}

	var parsed vmLabelValuesResponse
	if err := json.NewDecoder(resp.Body).Decode(&parsed); err != nil {
		span.RecordError(err)
		span.SetStatus(codes.Error, err.Error())
		return nil, err
	}
	sort.Strings(parsed.Data)
	return parsed.Data, nil
}
