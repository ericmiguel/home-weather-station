<script>
  import { onMount } from 'svelte';
  import Chart from 'chart.js/auto';

  let {
    title,
    label,
    color = '#00ff66',
    bgColor = 'rgba(0, 255, 102, 0.08)',
    labels = [],
    values = [],
    heightClass = 'h-64',
    unit = '',
  } = $props();

  let canvasEl;
  let chart;

  onMount(() => {
    chart = new Chart(canvasEl.getContext('2d'), {
      type: 'line',
      data: {
        labels: [],
        datasets: [
          {
            label,
            data: [],
            borderColor: color,
            backgroundColor: bgColor,
            borderWidth: 1.5,
            tension: 0,
            fill: true,
            pointRadius: 1.5,
            pointHoverRadius: 4,
            pointBackgroundColor: color,
            pointBorderColor: '#000000',
            pointBorderWidth: 1,
          },
        ],
      },
      options: {
        responsive: true,
        maintainAspectRatio: false,
        animation: false,
        interaction: {
          mode: 'index',
          intersect: false,
        },
        plugins: {
          legend: { display: false },
          tooltip: {
            backgroundColor: '#000000',
            borderColor: '#00ff66',
            borderWidth: 1,
            cornerRadius: 0,
            titleColor: '#00ff66',
            bodyColor: '#b3ffd1',
            titleFont: { family: 'ui-monospace, monospace', size: 11 },
            bodyFont: { family: 'ui-monospace, monospace', size: 12 },
            padding: 8,
            callbacks: {
              label(ctx) {
                const v = ctx.parsed.y;
                return `${label}: ${v}${unit}`;
              },
            },
          },
        },
        scales: {
          x: {
            ticks: {
              color: 'rgba(0, 255, 102, 0.65)',
              maxTicksLimit: 10,
              font: { family: 'ui-monospace, monospace', size: 10 },
            },
            grid: {
              color: 'rgba(0, 255, 102, 0.12)',
              lineWidth: 1,
            },
            border: {
              color: 'rgba(0, 255, 102, 0.45)',
            },
          },
          y: {
            ticks: {
              color: 'rgba(0, 255, 102, 0.65)',
              font: { family: 'ui-monospace, monospace', size: 10 },
            },
            grid: {
              color: 'rgba(0, 255, 102, 0.12)',
              lineWidth: 1,
            },
            border: {
              color: 'rgba(0, 255, 102, 0.45)',
            },
          },
        },
      },
    });

    return () => {
      chart?.destroy();
      chart = undefined;
    };
  });

  $effect(() => {
    if (!chart) return;
    chart.data.labels = labels;
    chart.data.datasets[0].data = values;
    chart.update('none');
  });
</script>

<div class="bg-[#020804] border border-[#00ff66]/60 p-4">
  <div class="flex items-center justify-between border-b border-[#00ff66]/25 pb-2 mb-3">
    <h2 class="text-xs uppercase tracking-[0.2em] text-[#00ff66]">
      &gt; {title}
    </h2>
    <span class="text-[10px] uppercase tracking-widest text-[#00ff66]/55 tabular-nums">
      {values.length} PTS
    </span>
  </div>
  <div class={heightClass}>
    <canvas bind:this={canvasEl}></canvas>
  </div>
</div>
