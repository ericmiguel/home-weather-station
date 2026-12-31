package main

import (
	"context"
	"fmt"
	"log"
	"net/http"
	"os"
	"strconv"
	"time"

	"github.com/gin-gonic/gin"
	"go.opentelemetry.io/otel"
	"go.opentelemetry.io/otel/attribute"
	"go.opentelemetry.io/otel/codes"
)

const defaultListenAddr = ":8080"

var allowedSteps = map[string]bool{
	"":    true,
	"raw": true,
	"5m":  true,
	"10m": true,
	"15m": true,
	"30m": true,
	"1h":  true,
}

type SensorData struct {
	Timestamp string  `json:"timestamp,omitempty"`
	Station   string  `json:"station,omitempty"`
	Temp      float64 `json:"temp"`
	Umid      int     `json:"umid"`
	Press     int     `json:"press"`
	IP        string  `json:"ip"`
}

func envOrDefault(key, fallback string) string {
	if v := os.Getenv(key); v != "" {
		return v
	}
	return fallback
}

func corsMiddleware() gin.HandlerFunc {
	return func(c *gin.Context) {
		c.Header("Access-Control-Allow-Origin", "*")
		c.Header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
		c.Header("Access-Control-Allow-Headers", "Content-Type")

		if c.Request.Method == http.MethodOptions {
			c.AbortWithStatus(http.StatusNoContent)
			return
		}
		c.Next()
	}
}

func telemetryMiddleware(logger *LogClient) gin.HandlerFunc {
	tracer := otel.Tracer(serviceName)
	return func(c *gin.Context) {
		start := time.Now()
		ctx, span := tracer.Start(c.Request.Context(), fmt.Sprintf("%s %s", c.Request.Method, c.FullPath()))
		c.Request = c.Request.WithContext(ctx)

		c.Next()

		status := c.Writer.Status()
		latency := time.Since(start)
		span.SetAttributes(
			attribute.String("http.method", c.Request.Method),
			attribute.String("http.route", c.FullPath()),
			attribute.Int("http.status_code", status),
			attribute.String("client.address", c.ClientIP()),
		)
		if status >= 500 {
			span.SetStatus(codes.Error, http.StatusText(status))
		}
		span.End()

		level := "info"
		if status >= 500 {
			level = "error"
		} else if status >= 400 {
			level = "warn"
		}

		logger.Log(ctx, level, fmt.Sprintf("%s %s -> %d (%s)", c.Request.Method, c.Request.URL.Path, status, latency.Round(time.Millisecond)), map[string]any{
			"http_method": c.Request.Method,
			"http_path":   c.Request.URL.Path,
			"http_status": status,
			"latency_ms":  latency.Milliseconds(),
			"client_ip":   c.ClientIP(),
		})
	}
}

func main() {
	listenAddr := envOrDefault("LISTEN_ADDR", defaultListenAddr)
	vmURL := envOrDefault("VICTORIA_METRICS_URL", "http://localhost:8428")
	vlURL := envOrDefault("VICTORIA_LOGS_URL", "http://localhost:9428")
	vtURL := envOrDefault("VICTORIA_TRACES_URL", "http://localhost:10428/insert/opentelemetry/v1/traces")

	ctx := context.Background()
	shutdownTracer, err := initTracer(ctx, vtURL)
	if err != nil {
		log.Fatalf("failed to initialize tracing: %v", err)
	}
	defer func() {
		shutdownCtx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		_ = shutdownTracer(shutdownCtx)
	}()

	logger := newLogClient(vlURL)
	defer logger.Close()

	metrics := newMetricsClient(vmURL)

	r := gin.New()
	r.Use(gin.Recovery())
	r.Use(corsMiddleware())
	r.Use(telemetryMiddleware(logger))

	r.GET("/health", func(c *gin.Context) {
		c.JSON(http.StatusOK, gin.H{"status": "ok"})
	})

	r.GET("/stations", func(c *gin.Context) {
		stations, err := metrics.QueryStations(c.Request.Context())
		if err != nil {
			logger.Log(c.Request.Context(), "error", fmt.Sprintf("failed to list stations: %v", err), nil)
			c.JSON(http.StatusBadGateway, gin.H{"error": "failed to query victoria-metrics"})
			return
		}
		c.JSON(http.StatusOK, stations)
	})

	r.GET("/dados", func(c *gin.Context) {
		limit := 0
		if q := c.Query("limit"); q != "" {
			n, err := strconv.Atoi(q)
			if err != nil || n < 0 {
				c.JSON(http.StatusBadRequest, gin.H{"error": "invalid limit parameter"})
				return
			}
			limit = n
		}

		lookback := 1 * time.Hour
		if q := c.Query("range"); q != "" {
			d, err := time.ParseDuration(q)
			if err != nil || d <= 0 {
				c.JSON(http.StatusBadRequest, gin.H{"error": "invalid range parameter"})
				return
			}
			lookback = d
		}

		step := c.Query("step")
		if !allowedSteps[step] {
			c.JSON(http.StatusBadRequest, gin.H{"error": "invalid step parameter (allowed: raw, 5m, 10m, 15m, 30m, 1h)"})
			return
		}

		station := c.Query("station")
		data, err := metrics.QueryReadings(c.Request.Context(), station, limit, lookback, step)
		if err != nil {
			logger.Log(c.Request.Context(), "error", fmt.Sprintf("failed to query metrics: %v", err), map[string]any{
				"station": station,
				"range":   lookback.String(),
				"step":    step,
			})
			c.JSON(http.StatusBadGateway, gin.H{"error": "failed to query victoria-metrics"})
			return
		}
		c.JSON(http.StatusOK, data)
	})

	r.POST("/dados", func(c *gin.Context) {
		var d SensorData
		if err := c.ShouldBindJSON(&d); err != nil {
			logger.Log(c.Request.Context(), "warn", fmt.Sprintf("invalid JSON from %s: %v", c.ClientIP(), err), map[string]any{
				"client_ip": c.ClientIP(),
			})
			c.JSON(http.StatusBadRequest, gin.H{"error": err.Error()})
			return
		}

		if d.IP == "" {
			d.IP = c.ClientIP()
		}
		if d.Station == "" {
			d.Station = "default"
		}

		now := time.Now()
		if err := metrics.WriteReading(c.Request.Context(), now, d); err != nil {
			logger.Log(c.Request.Context(), "error", fmt.Sprintf("failed to write to victoria-metrics: %v", err), map[string]any{
				"station": d.Station,
				"ip":      d.IP,
			})
			c.JSON(http.StatusBadGateway, gin.H{"error": "failed to write to victoria-metrics"})
			return
		}

		logger.Log(c.Request.Context(), "info",
			fmt.Sprintf("Reading saved: station=%s temp=%.1fC humidity=%d%% pressure=%dhPa ip=%s", d.Station, d.Temp, d.Umid, d.Press, d.IP),
			map[string]any{
				"station": d.Station,
				"temp_c":  d.Temp,
				"umid":    d.Umid,
				"press":   d.Press,
				"ip":      d.IP,
			},
		)

		c.JSON(http.StatusCreated, gin.H{
			"status":    "saved",
			"station":   d.Station,
			"timestamp": now.Format(time.RFC3339),
		})
	})

	logger.Log(ctx, "info", fmt.Sprintf("Server listening on %s (VM=%s VL=%s VT=%s)", listenAddr, vmURL, vlURL, vtURL), nil)
	if err := r.Run(listenAddr); err != nil {
		log.Fatal(err)
	}
}
