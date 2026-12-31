export function getApiBaseUrl() {
  if (import.meta.env.VITE_API_URL) {
    return import.meta.env.VITE_API_URL.replace(/\/$/, '');
  }
  const host = window.location.hostname || 'localhost';
  return `http://${host}:8080`;
}

export const API_BASE_URL = getApiBaseUrl();

export function formatTimeLabel(isoStr, range = '1h') {
  const d = new Date(isoStr);
  if (isNaN(d)) return isoStr;

  if (range === '24h') {
    return d.toLocaleTimeString('en-US', {
      hour: '2-digit',
      minute: '2-digit',
      hour12: false,
    });
  }

  if (range === '10m') {
    return d.toLocaleTimeString('en-US', {
      hour: '2-digit',
      minute: '2-digit',
      second: '2-digit',
      hour12: false,
    });
  }

  return d.toLocaleTimeString('en-US', {
    hour: '2-digit',
    minute: '2-digit',
    hour12: false,
  });
}

export function formatFullTimestamp(isoStr) {
  const d = new Date(isoStr);
  if (isNaN(d)) return isoStr;
  return d.toLocaleString('en-US', {
    month: 'short',
    day: '2-digit',
    hour: '2-digit',
    minute: '2-digit',
    second: '2-digit',
    hour12: false,
  });
}

export async function fetchReadings({ range = '1h', step = 'raw', station = '' } = {}) {
  const params = new URLSearchParams({ range, step });
  if (station) {
    params.set('station', station);
  }
  const res = await fetch(`${API_BASE_URL}/dados?${params.toString()}`);
  if (!res.ok) {
    throw new Error(`HTTP ${res.status}`);
  }
  return res.json();
}

export async function fetchStations() {
  const res = await fetch(`${API_BASE_URL}/stations`);
  if (!res.ok) {
    throw new Error(`HTTP ${res.status}`);
  }
  return res.json();
}
