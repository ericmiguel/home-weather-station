<script>
  import { onMount } from 'svelte';
  import MetricCard from './lib/MetricCard.svelte';
  import AmplitudeCard from './lib/AmplitudeCard.svelte';
  import LineChart from './lib/LineChart.svelte';
  import {
    API_BASE_URL,
    fetchReadings,
    fetchStations,
    formatFullTimestamp,
    formatTimeLabel,
  } from './lib/api.js';

  const POLL_INTERVAL_SECONDS = 10;

  const RANGE_OPTIONS = [
    { value: '10m', label: '10M' },
    { value: '1h', label: '1H' },
    { value: '6h', label: '6H' },
    { value: '24h', label: '24H' },
  ];

  const STEP_OPTIONS = [
    { value: 'raw', label: 'RAW' },
    { value: '5m', label: '5M' },
    { value: '10m', label: '10M' },
    { value: '15m', label: '15M' },
    { value: '30m', label: '30M' },
    { value: '1h', label: '1H' },
  ];

  let readings = $state([]);
  let stations = $state([]);
  let selectedStation = $state('');
  let selectedRange = $state('1h');
  let selectedStep = $state('raw');
  let loading = $state(true);
  let error = $state('');
  let secondsUntilRefresh = $state(POLL_INTERVAL_SECONDS);

  const last = $derived(readings.length ? readings[readings.length - 1] : null);
  const labels = $derived(readings.map((r) => formatTimeLabel(r.timestamp, selectedRange)));
  const tempValues = $derived(readings.map((r) => r.temp));
  const umidValues = $derived(readings.map((r) => r.umid));
  const pressValues = $derived(readings.map((r) => r.press));

  function computeAmplitude(rows, field) {
    if (!rows.length) return null;
    let minItem = rows[0];
    let maxItem = rows[0];
    for (const r of rows) {
      if (Number(r[field]) < Number(minItem[field])) minItem = r;
      if (Number(r[field]) > Number(maxItem[field])) maxItem = r;
    }
    const min = Number(minItem[field]);
    const max = Number(maxItem[field]);
    return {
      min,
      max,
      delta: max - min,
      minTime: formatTimeLabel(minItem.timestamp, selectedRange),
      maxTime: formatTimeLabel(maxItem.timestamp, selectedRange),
    };
  }

  const tempAmplitude = $derived(computeAmplitude(readings, 'temp'));
  const umidAmplitude = $derived(computeAmplitude(readings, 'umid'));

  const modeSummary = $derived(
    selectedStep === 'raw'
      ? `WINDOW ${selectedRange.toUpperCase()} / RAW 1M`
      : `WINDOW ${selectedRange.toUpperCase()} / AVG ${selectedStep.toUpperCase()}`
  );

  const refreshLabel = $derived(
    loading ? '[SYNCING...]' : `[REFRESH ${String(secondsUntilRefresh).padStart(2, '0')}S]`
  );

  async function loadData() {
    secondsUntilRefresh = POLL_INTERVAL_SECONDS;
    try {
      const [rows, stationList] = await Promise.all([
        fetchReadings({
          range: selectedRange,
          step: selectedStep,
          station: selectedStation,
        }),
        fetchStations().catch(() => stations),
      ]);
      readings = rows;
      stations = stationList;
      error = '';
    } catch (err) {
      error = err.message;
    } finally {
      loading = false;
    }
  }

  function selectRange(range) {
    if (selectedRange === range) return;
    selectedRange = range;
    loading = true;
    loadData();
  }

  function selectStep(step) {
    if (selectedStep === step) return;
    selectedStep = step;
    loading = true;
    loadData();
  }

  function handleStationChange(event) {
    selectedStation = event.target.value;
    loading = true;
    loadData();
  }

  function handleManualRefresh() {
    loading = true;
    loadData();
  }

  onMount(() => {
    loadData();
    const timer = setInterval(() => {
      if (secondsUntilRefresh <= 1) {
        loadData();
      } else {
        secondsUntilRefresh -= 1;
      }
    }, 1000);
    return () => clearInterval(timer);
  });
</script>

<main class="max-w-7xl mx-auto px-4 py-6">
  <!-- Terminal Header -->
  <header class="border border-[#00ff66]/60 bg-[#020804] p-4 mb-6">
    <div>
      <h1 class="text-xl sm:text-2xl font-bold uppercase tracking-[0.2em] text-[#00ff66]">
        // LAIR 301
      </h1>
    </div>

    <!-- Control Bar -->
    <div class="mt-4 pt-4 border-t border-[#00ff66]/25 flex flex-wrap items-center justify-between gap-4">
      <div class="flex flex-wrap items-center gap-4">
        <!-- Time Range Selector -->
        <div class="flex items-center gap-2">
          <span class="text-[10px] uppercase tracking-[0.2em] text-[#00ff66]/60">RANGE:</span>
          <div class="flex border border-[#00ff66]/60">
            {#each RANGE_OPTIONS as opt}
              <button
                type="button"
                onclick={() => selectRange(opt.value)}
                class="px-2.5 py-1 text-[11px] uppercase tracking-wider border-r last:border-r-0 border-[#00ff66]/40 cursor-pointer transition-colors {selectedRange === opt.value
                  ? 'bg-[#00ff66] text-black font-bold'
                  : 'bg-black text-[#00ff66]/80 hover:bg-[#00ff66]/15'}"
              >
                {opt.label}
              </button>
            {/each}
          </div>
        </div>

        <!-- Aggregation Selector -->
        <div class="flex items-center gap-2">
          <span class="text-[10px] uppercase tracking-[0.2em] text-[#00ff66]/60">AGG:</span>
          <div class="flex border border-[#00ff66]/60">
            {#each STEP_OPTIONS as opt}
              <button
                type="button"
                onclick={() => selectStep(opt.value)}
                class="px-2.5 py-1 text-[11px] uppercase tracking-wider border-r last:border-r-0 border-[#00ff66]/40 cursor-pointer transition-colors {selectedStep === opt.value
                  ? 'bg-[#00ff66] text-black font-bold'
                  : 'bg-black text-[#00ff66]/80 hover:bg-[#00ff66]/15'}"
              >
                {opt.label}
              </button>
            {/each}
          </div>
        </div>
      </div>

      <div class="flex flex-wrap items-center gap-3">
        {#if stations.length > 0}
          <div class="flex items-center gap-2">
            <label for="station-select" class="text-[10px] uppercase tracking-[0.2em] text-[#00ff66]/60">
              STATION:
            </label>
            <select
              id="station-select"
              value={selectedStation}
              onchange={handleStationChange}
              class="bg-black border border-[#00ff66]/60 text-[#00ff66] text-[11px] uppercase tracking-wider px-2.5 py-1 focus:outline-none focus:border-[#00ff66]"
            >
              <option value="">ALL STATIONS</option>
              {#each stations as station}
                <option value={station}>{station.toUpperCase()}</option>
              {/each}
            </select>
          </div>
        {/if}

        <span class="text-[10px] uppercase tracking-[0.18em] text-[#00ff66]/50">
          {modeSummary}
        </span>

        <button
          type="button"
          onclick={handleManualRefresh}
          class="border border-[#00ff66]/60 bg-black px-3 py-1 text-[11px] uppercase tracking-[0.18em] text-[#00ff66] hover:bg-[#00ff66] hover:text-black transition-colors cursor-pointer tabular-nums"
        >
          {refreshLabel}
        </button>
      </div>
    </div>
  </header>

  <!-- Summary Cards -->
  <section class="grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-4 gap-4 mb-6">
    {#if error}
      <div class="col-span-1 sm:col-span-2 lg:col-span-4 bg-[#020804] border border-[#ff4d4d] p-4">
        <p class="text-xs uppercase tracking-wider text-[#ff4d4d]">
          [ERROR] FAILED TO CONNECT TO API ({API_BASE_URL})
        </p>
      </div>
    {:else if loading && !last}
      <div class="col-span-1 sm:col-span-2 lg:col-span-4 bg-[#020804] border border-[#00ff66]/40 p-4">
        <p class="text-xs uppercase tracking-[0.2em] text-[#00ff66]/70">
          [LOADING] QUERYING VICTORIAMETRICS...
        </p>
      </div>
    {:else if !last}
      <div class="col-span-1 sm:col-span-2 lg:col-span-4 bg-[#020804] border border-[#00ff66]/40 p-4">
        <p class="text-xs uppercase tracking-[0.16em] text-[#00ff66]/70">
          [NO DATA] NO READINGS FOUND FOR SELECTED WINDOW ({selectedRange.toUpperCase()})
        </p>
      </div>
    {:else}
      <MetricCard
        label="TEMPERATURE"
        value="{Number(last.temp).toFixed(1)} °C"
        subtitle={selectedStep === 'raw' ? 'LATEST SAMPLE' : `AVG (${selectedStep.toUpperCase()})`}
        valueClass="text-[#00ff66]"
      />
      <MetricCard
        label="HUMIDITY"
        value="{Number(last.umid)}%"
        subtitle={selectedStep === 'raw' ? 'LATEST SAMPLE' : `AVG (${selectedStep.toUpperCase()})`}
        valueClass="text-[#33ffbb]"
      />
      <MetricCard
        label="PRESSURE"
        value="{Number(last.press)} hPa"
        subtitle={selectedStep === 'raw' ? 'LATEST SAMPLE' : `AVG (${selectedStep.toUpperCase()})`}
        valueClass="text-[#99ff33]"
      />
      <MetricCard
        label="LAST READING"
        value={formatTimeLabel(last.timestamp, selectedRange)}
        subtitle="{(last.station || 'default').toUpperCase()}{last.ip ? ` // ${last.ip}` : ''} // {formatFullTimestamp(last.timestamp)}"
        sizeClass="text-2xl font-bold"
        valueClass="text-[#00ff66]"
      />
    {/if}
  </section>

  <!-- Amplitude Cards -->
  {#if !error && tempAmplitude && umidAmplitude}
    <section class="grid grid-cols-1 lg:grid-cols-2 gap-4 mb-6">
      <AmplitudeCard
        label="TEMPERATURE AMPLITUDE ({selectedRange.toUpperCase()})"
        unit=" °C"
        amplitude={tempAmplitude.delta.toFixed(1)}
        minValue={tempAmplitude.min.toFixed(1)}
        minTime={tempAmplitude.minTime}
        maxValue={tempAmplitude.max.toFixed(1)}
        maxTime={tempAmplitude.maxTime}
        valueClass="text-[#00ff66]"
      />
      <AmplitudeCard
        label="HUMIDITY AMPLITUDE ({selectedRange.toUpperCase()})"
        unit="%"
        amplitude={String(Math.round(umidAmplitude.delta))}
        minValue={String(Math.round(umidAmplitude.min))}
        minTime={umidAmplitude.minTime}
        maxValue={String(Math.round(umidAmplitude.max))}
        maxTime={umidAmplitude.maxTime}
        valueClass="text-[#33ffbb]"
      />
    </section>
  {/if}

  <!-- Charts -->
  <section class="grid grid-cols-1 lg:grid-cols-2 gap-4 mb-4">
    <LineChart
      title="TEMPERATURE (°C)"
      label="TEMP"
      unit=" °C"
      color="#00ff66"
      bgColor="rgba(0, 255, 102, 0.08)"
      {labels}
      values={tempValues}
    />
    <LineChart
      title="HUMIDITY (%)"
      label="HUMIDITY"
      unit="%"
      color="#33ffbb"
      bgColor="rgba(51, 255, 187, 0.08)"
      {labels}
      values={umidValues}
    />
  </section>

  <section>
    <LineChart
      title="ATMOSPHERIC PRESSURE (hPa)"
      label="PRESSURE"
      unit=" hPa"
      color="#99ff33"
      bgColor="rgba(153, 255, 51, 0.08)"
      heightClass="h-72"
      {labels}
      values={pressValues}
    />
  </section>
</main>
