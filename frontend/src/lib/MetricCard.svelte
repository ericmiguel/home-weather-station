<script>
  let {
    label,
    value,
    subtitle = '',
    sizeClass = 'text-3xl font-bold',
    valueClass = 'text-[#00ff66]',
  } = $props();
</script>

<div class="bg-[#020804] border border-[#00ff66]/60 p-4">
  <p class="text-[11px] uppercase tracking-[0.2em] text-[#00ff66]/65">
    [ {label} ]
  </p>
  <p class="{sizeClass} {valueClass} mt-2 tabular-nums tracking-tight">
    {value}
  </p>
  {#if subtitle}
    <p class="text-[11px] text-[#00ff66]/55 mt-2 uppercase tracking-wider truncate">
      {subtitle}
    </p>
  {/if}
</div>
