<script>
  let {
    label,
    unit = '',
    amplitude,
    minValue,
    minTime,
    maxValue,
    maxTime,
    valueClass = 'text-[#00ff66]',
  } = $props();
</script>

<div class="bg-[#020804] border border-[#00ff66]/60 p-4">
  <div class="flex items-center justify-between border-b border-[#00ff66]/25 pb-2 mb-3">
    <p class="text-[11px] uppercase tracking-[0.2em] text-[#00ff66]/65">
      [ {label} ]
    </p>
    <p class="text-sm font-bold {valueClass} tabular-nums">
      Δ {amplitude}{unit}
    </p>
  </div>

  <div class="grid grid-cols-2 gap-4">
    <div class="border border-[#00ff66]/30 bg-black p-3">
      <p class="text-[10px] uppercase tracking-[0.2em] text-[#00ff66]/55">
        MIN
      </p>
      <p class="text-2xl font-bold {valueClass} mt-1 tabular-nums">
        {minValue}{unit}
      </p>
      <p class="text-[11px] text-[#00ff66]/60 mt-1 uppercase tabular-nums">
        AT {minTime}
      </p>
    </div>

    <div class="border border-[#00ff66]/30 bg-black p-3">
      <p class="text-[10px] uppercase tracking-[0.2em] text-[#00ff66]/55">
        MAX
      </p>
      <p class="text-2xl font-bold {valueClass} mt-1 tabular-nums">
        {maxValue}{unit}
      </p>
      <p class="text-[11px] text-[#00ff66]/60 mt-1 uppercase tabular-nums">
        AT {maxTime}
      </p>
    </div>
  </div>
</div>
