FROM golang:alpine AS builder

WORKDIR /app
COPY go.mod go.sum ./
RUN go mod download

COPY *.go ./
RUN CGO_ENABLED=0 GOOS=linux go build -o /arduino-sensor-server .

FROM alpine:3.21
RUN apk add --no-cache ca-certificates tzdata

COPY --from=builder /arduino-sensor-server /usr/local/bin/arduino-sensor-server

EXPOSE 8080
ENTRYPOINT ["arduino-sensor-server"]
