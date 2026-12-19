#!/usr/bin/env raku
# Summarise a floating-bar drag recorded with XEROTOP_DRAG_TRACE (Raku port).
#
#   XEROTOP_DRAG_TRACE=/tmp/drag.csv xerotop-qt      # drag the bar, then quit
#   tools/analyze_drag_trace.raku /tmp/drag.csv
#   tools/analyze_drag_trace.raku --selftest

use v6;

constant @COLUMNS = <t_us kind ev_ms lx ly cx cy ax ay px py n>;

sub load-trace(Str:D $path --> Array) {
    my @rows;
    for $path.IO.lines -> $line {
        next if $line eq '';
        my @v = $line.split(',', :skip-empty(False));
        next if !@v || @v[0] eq 't_us';
        die "bad row in $path: $line\n" unless @v.elems == @COLUMNS.elems;
        my %r = @COLUMNS Z=> @v;
        for @COLUMNS.grep(* ne 'kind') -> $key { %r{$key} = %r{$key}.Int; }
        @rows.push(%r);
    }
    @rows.Array;
}

sub split-drags(@rows --> Array) {
    my @drags;
    my $current;
    for @rows -> $row {
        $current = [] if $row<kind> eq 'press';
        $current.push($row) if $current.defined;
        if $row<kind> eq 'release' && $current.defined {
            @drags.push($current);
            $current = Nil;
        }
    }
    @drags.push($current) if $current.defined && $current.elems;
    @drags.Array;
}

sub pct(@values, Numeric:D $q) {
    return NaN unless @values;
    my @ordered = @values.sort(* <=> *);
    my $index = ($q * (@ordered.elems - 1)).round.Int;
    $index = @ordered.elems - 1 if $index >= @ordered.elems;
    @ordered[$index];
}

# Python uses round-half-even for formatting; Raku's sprintf uses half-up.
sub py-round-half-even(Numeric:D $x, Int:D $digits = 1 --> Numeric) {
    my $scale = 10 ** $digits;
    my $n = $x * $scale;
    my $sign = $n < 0 ?? -1 !! 1;
    $n = $n.abs;
    my $floor = $n.floor;
    my $frac = $n - $floor;
    my $r = $frac < 0.5 ?? $floor
        !! $frac > 0.5 ?? $floor + 1
        !! ($floor %% 2 ?? $floor !! $floor + 1);
    $sign * $r / $scale;
}

sub fmt1(Numeric:D $x --> Str) {
    my $v = py-round-half-even($x, 1);
    # Format with one decimal, preserving sign/zero.
    my $s = sprintf('%.1f', $v); # value is already rounded to one decimal
    $s;
}

sub describe(@values, Numeric:D $scale = 1, Str:D $unit = 'ms') {
    return 'n/a' unless @values;
    my @v = @values.map(* / $scale);
    sprintf('p50 %s  p95 %s  max %s %s', fmt1(pct(@v, .5)), fmt1(pct(@v, .95)), fmt1(@v.max), $unit);
}

sub median(@values) {
    return 0 unless @values;
    my @v = @values.sort(* <=> *);
    return @v[@v.elems div 2] if @v.elems % 2;
    (@v[@v.elems div 2 - 1] + @v[@v.elems div 2]) / 2;
}

sub median-excluding(@values, Int:D $index, Int:D $radius = 3) {
    my @window;
    my $lo = max(0, $index - $radius);
    my $hi = min(@values.end, $index + $radius);
    for $lo .. $hi -> $i { @window.push(@values[$i]) if $i != $index; }
    median(@window);
}

sub classify-windows(@drag --> Array) {
    my @events = @drag.grep({ .<kind> eq 'margin' || .<kind> eq 'move' || .<kind> eq 'paint' });
    my $press = @drag[0];
    my @committed = $press<cx>;
    my @windows;
    my $current;
    for @events -> $r {
        if $r<kind> eq 'margin' {
            @committed.push($r<px>);
            $current = { t => $r<t_us>, old => @committed[*-2], new => @committed[*-1], moves => [], paints => 0 };
            @windows.push($current);
        } elsif $current.defined && $r<kind> eq 'move' {
            $current<moves>.push($r);
        } elsif $current.defined && $r<kind> eq 'paint' {
            $current<paints>++;
        }
    }
    my $previous;
    for ^@windows.elems -> $k {
        my $w = @windows[$k];
        my @labels;
        for @($w<moves>) -> $s {
            my $go = $w<old> + $s<lx>;
            my $gn = $w<new> + $s<lx>;
            my $stale;
            if !$previous.defined || abs($gn - $previous) <= abs($go - $previous) {
                $previous = $gn;
                $stale = False;
            } else {
                $previous = $go;
                $stale = True;
            }
            @labels.push($stale);
        }
        $w<newest_stale> = @labels ?? @labels[*-1] !! Nil;
        $w<gap_ms> = $k + 1 < @windows.elems ?? (@windows[$k + 1]<t> - $w<t>) / 1000 !! Nil;
    }
    @windows.Array;
}

sub analyse(@drag --> Hash) {
    my @moves   = @drag.grep({ .<kind> eq 'move' });
    my @frames  = @drag.grep({ .<kind> eq 'frame' });
    my @paints  = @drag.grep({ .<kind> eq 'paint' });
    my @margins = @drag.grep({ .<kind> eq 'margin' });

    my %out = duration_s => (@drag[*-1]<t_us> - @drag[0]<t_us>) / 1e6,
              moves => @moves.elems, frames => @frames.elems, margins => @margins.elems;
    %out<frame_ms> = @frames.elems > 1
        ?? (1 ..^ @frames.elems).map({ @frames[$_]<t_us> - @frames[$_-1]<t_us> }).Array
        !! [];
    %out<samples_per_frame> = @frames.map(*<n>).Array;
    %out<paint_us> = @paints.map(*<n>).Array;
    my @ev = @moves.elems > 1
        ?? (1 ..^ @moves.elems).map({ @moves[$_]<ev_ms> - @moves[$_-1]<ev_ms> })
        !! ();
    %out<event_gap_ms> = @ev.grep(* >= 0).Array;

    my @paint-ends = @paints.map(*<t_us>);
    my @latency;
    for @margins -> $m {
        my $later = @paint-ends.first(* >= $m<t_us>);
        @latency.push($later - $m<t_us>) if $later.defined;
    }
    %out<margin_to_paint_us> = @latency.Array;

    if @moves.elems >= 3 {
        my ($travel-x, $travel-y) = (0, 0);
        for 1 ..^ @moves.elems -> $i {
            $travel-x += abs((@moves[$i]<cx> + @moves[$i]<lx>) - (@moves[$i-1]<cx> + @moves[$i-1]<lx>));
            $travel-y += abs((@moves[$i]<cy> + @moves[$i]<ly>) - (@moves[$i-1]<cy> + @moves[$i-1]<ly>));
        }
        my $axis = $travel-x >= $travel-y ?? 'x' !! 'y';
        my @pos = @moves.map({ .{'c' ~ $axis} + .{'l' ~ $axis} });
        my @committed = @moves.map({ .{'c' ~ $axis} });
        my @dP = (1 ..^ @pos.elems).map({ @pos[$_] - @pos[$_-1] });
        my @dS = (1 ..^ @committed.elems).map({ @committed[$_] - @committed[$_-1] });
        my ($steps, $suspects) = (0, 0);
        for ^@dS.elems -> $i {
            my $step = @dS[$i];
            next if abs($step) < 2;
            $steps++;
            my $residual = @dP[$i] - median-excluding(@dP, $i);
            $suspects++ if abs($residual) >= max(2, .5 * abs($step));
        }
        my @commanded = @dS.grep({ abs($_) >= 2 }).map({ abs($_) });
        my $threshold = max(2, .5 * (@commanded ?? median(@commanded) !! 0));
        my @residuals = (^@dP.elems).map({ @dP[$_] - median-excluding(@dP, $_) });
        my $zigzags = 0;
        for 1 ..^ @residuals.elems -> $i {
            $zigzags++ if abs(@residuals[$i-1]) >= $threshold
                && abs(@residuals[$i]) >= $threshold
                && @residuals[$i-1] * @residuals[$i] < 0;
        }
        %out<axis> = $axis;
        %out<steps> = $steps;
        %out<suspects> = $suspects;
        %out<zigzags> = $zigzags;
        my @cmd = @margins.map({ .{'p' ~ $axis} });
        my $net = @cmd.elems > 1 ?? @cmd[*-1] - @cmd[0] !! 0;
        my $backward = 0;
        for 1 ..^ @cmd.elems -> $i { $backward++ if (@cmd[$i] - @cmd[$i-1]) * $net < 0; }
        %out<backward> = $backward;
        %out<commanded_steps> = max(0, @cmd.elems - 1);
    }
    %out;
}

sub report(Int:D $index, @drag) {
    my %a = analyse(@drag);
    printf "drag %d: %.2fs, %d samples, %d frames, %d margin requests\n",
        $index, %a<duration_s>, %a<moves>, %a<frames>, %a<margins>;
    say '  frame interval      ' ~ describe(%a<frame_ms>, 1000, 'ms');
    my $spf = %a<samples_per_frame>;
    my $spf-count = $spf.elems;
    my $spf-max = 0;
    my $spf-none = 0;
    my @spf-values;
    for ^$spf-count -> $i {
        my $value = $spf[$i];
        @spf-values.push($value);
        $spf-max = $value if $value > $spf-max;
        $spf-none++ if $value == 0;
    }
    my $spf-p50 = 0;
    if $spf-count {
        my @spf-sorted = @spf-values.sort(* <=> *);
        my $median-index = (0.5 * ($spf-count - 1)).round.Int;
        $spf-p50 = @spf-sorted[$median-index];
    }
    say '  samples per frame   p50 ' ~ $spf-p50
        ~ '  max ' ~ $spf-max
        ~ '  (frames with none: ' ~ $spf-none ~ ')';
    say '  pointer event gap   ' ~ describe(%a<event_gap_ms>, 1, 'ms');
    say '  paint time          ' ~ describe(%a<paint_us>, 1000, 'ms');
    say '  margin -> paint end ' ~ describe(%a<margin_to_paint_us>, 1000, 'ms');
    unless %a<steps>:exists {
        say "  too few samples to judge\n";
        return Nil;
    }
    my $jump-frac = %a<steps> ?? %a<suspects> / %a<steps> !! 0;
    my $frac = $jump-frac;
    my @windows-for-verdict = classify-windows(@drag).grep({ .<newest_stale>.defined });
    if @windows-for-verdict.elems >= 20 {
        my $stale-n = @windows-for-verdict.grep({ .<newest_stale> }).elems;
        $frac = $stale-n / @windows-for-verdict.elems;
    }
    printf "  stale-sample test (%s axis): %d of %d commanded steps (%.0f%%) were followed by a pointer jump matching the step; %d jump-and-return pairs\n",
        %a<axis>, %a<suspects>, %a<steps>, 100*$jump-frac, %a<zigzags>;
    printf "  commanded steps against the drag direction: %d of %d\n", %a<backward>, %a<commanded_steps>;

    my @windows = classify-windows(@drag).grep({ .<newest_stale>.defined && .<gap_ms>.defined });
    if @windows {
        my $stale = @windows.grep({ .<newest_stale> }).elems;
        printf "  frames whose newest sample was relative to the OLD position: %d of %d (%.0f%%)   [continuity heuristic]\n",
            $stale, @windows.elems, 100 * $stale / @windows.elems;
        say "  by time from one margin request to the next (the frame spacing):";
        for (["under 7 ms", 0, 7], ["7-10 ms", 7, 10], ["10-14 ms", 10, 14], ["over 14 ms", 14, 1e9]) -> $bucket {
            my ($name, $lo, $hi) = |$bucket;
            my @sel = @windows.grep({ .<gap_ms> >= $lo && .<gap_ms> < $hi });
            if @sel {
                my $bad = @sel.grep({ .<newest_stale> }).elems;
                printf "    %10s: %4d frames, stale %4d (%.0f%%)\n", $name, @sel.elems, $bad, 100 * $bad / @sel.elems;
            }
        }
        my @plain = @windows.grep({ .<paints> <= 1 }).map(*<gap_ms>);
        my @extra = @windows.grep({ .<paints> > 1 }).map(*<gap_ms>);
        if @plain && @extra {
            printf "  frame spacing p50: %s ms when the step painted once, %s ms when something else also painted (%d such steps)\n",
                fmt1(median(@plain)), fmt1(median(@extra)), @extra.elems;
        }
    }
    my $verdict = $frac >= .25
        ?? 'MANY samples are relative to a surface position the app did not expect. Stale pairing is a major source of the shake.'
        !! $frac >= .10
        ?? 'Some stale pairing is present; it contributes but may not be the only cause.'
        !! 'Stale pairing is rare in this recording. Look at frame pacing (frame interval, margin -> paint end) instead.';
    say "  verdict: $verdict\n";
    $frac;
}

# ---------------------------------------------------------------------------
# Self-test: synthetic traces from the control loop in the drag handler.
# Uses Python's random.Random-compatible MT19937 so --selftest matches Python.

sub mt-init-genrand(Int:D $seed --> Array) {
    my @mt = ($seed +& 0xffffffff);
    for 1 ..^ 624 -> $i {
        my $prev = @mt[$i - 1];
        @mt.push((1812433253 * ($prev +^ ($prev +> 30)) + $i) +& 0xffffffff);
    }
    @mt.Array;
}

sub mt-init(Int:D $seed --> Hash) {
    # Match Python's random.Random seed(int): init_by_array([seed]).
    my @mt = mt-init-genrand(19650218);
    my @key = ($seed +& 0xffffffff);
    my ($i, $j) = (1, 0);
    my $k = max(624, @key.elems);
    for ^$k {
        @mt[$i] = ((@mt[$i] +^ ((@mt[$i - 1] +^ (@mt[$i - 1] +> 30)) * 1664525)) + @key[$j] + $j) +& 0xffffffff;
        $i++; $j++;
        if $i >= 624 { @mt[0] = @mt[623]; $i = 1; }
        $j = 0 if $j >= @key.elems;
    }
    for ^623 {
        @mt[$i] = ((@mt[$i] +^ ((@mt[$i - 1] +^ (@mt[$i - 1] +> 30)) * 1566083941)) - $i) +& 0xffffffff;
        $i++;
        if $i >= 624 { @mt[0] = @mt[623]; $i = 1; }
    }
    @mt[0] = 0x80000000;
    { mt => @mt.Array, index => 624 };
}

sub mt-twist(%st) {
    my @mt = %st<mt>.Array;
    for ^624 -> $i {
        my $x = (@mt[$i] +& 0x80000000) +| (@mt[($i + 1) % 624] +& 0x7fffffff);
        my $xa = $x +> 1;
        $xa +^= 0x9908b0df if $x +& 1;
        @mt[$i] = @mt[($i + 397) % 624] +^ $xa;
    }
    %st<mt> = @mt.Array;
    %st<index> = 0;
}

sub mt-extract(%st --> Int) {
    mt-twist(%st) if %st<index> >= 624;
    my @mt = %st<mt>.Array;
    my $y = @mt[%st<index>];
    %st<index>++;
    $y +^= ($y +> 11);
    $y +^= ($y +< 7) +& 0x9d2c5680;
    $y +^= ($y +< 15) +& 0xefc60000;
    $y +^= ($y +> 18);
    $y +& 0xffffffff;
}

sub py-random(%st --> Num) {
    # Python random.Random.random()
    my $a = mt-extract(%st) +> 5;
    my $b = mt-extract(%st) +> 6;
    Num(($a * 67108864 + $b) / 9007199254740992);
}

sub synth(Str:D $path, Numeric:D $stale, Numeric:D $speed = 12, Int:D $frames = 300, Int:D $seed = 3) {
    my $grab = 40;
    my $pointer = 500e0;
    my $surface = $pointer - $grab;
    my $previous = $surface;
    my @lines = 't_us,kind,ev_ms,lx,ly,cx,cy,ax,ay,px,py,n';
    my $t = 0;
    @lines.push("$t,press,0,$grab,5,{$surface.Int},10,{$surface.Int},10,{$surface.Int},10,0");
    my $applied = $surface.Int;
    my $local = 0;
    my %rnd = mt-init($seed);
    for ^$frames {
        $t += 16667;
        my $per-frame = 2;
        for ^$per-frame -> $k {
            $pointer += $speed / $per-frame;
            my $ref = py-random(%rnd) < $stale ?? $previous !! $surface;
            $local = ($pointer - $ref).round.Int;
            my $tm = $t - 9000 + $k * 4000;
            @lines.push("$tm,move,{($tm / 1000).Int},$local,5,$applied,10,$applied,10,$applied,10,{$k+1}");
        }
        my $target = $applied + ($local - $grab);
        @lines.push("$t,frame,0,$local,5,$applied,10,$applied,10,$target,10,$per-frame");
        @lines.push("{$t+5},margin,0,0,0,$target,10,$applied,10,$target,10,0");
        @lines.push("{$t+900},paint,0,0,0,0,0,0,0,0,0,850");
        ($previous, $surface, $applied) = ($surface, $target, $target);
    }
    @lines.push("{$t+20000},release,0,$local,5,$applied,10,$applied,10,$applied,10,0");
    $path.IO.spurt(@lines.join("\n") ~ "\n");
}

sub selftest() {
    my $failures = 0;
    my $tmp = $*TMPDIR.add("drag-trace-{$*PID}");
    $tmp.mkdir unless $tmp.e;
    for ([0e0, False], [0.3, True]) -> $case {
        my ($stale, $expect-many) = |$case;
        my $path = $tmp.add("s$stale.csv").Str;
        synth($path, $stale);
        my @drags = split-drags(load-trace($path));
        my %a = analyse(@drags[0]);
        my $frac = %a<steps> ?? %a<suspects> / %a<steps> !! 0;
        my $ok = $expect-many ?? $frac >= .15 !! $frac < .05;
        printf "selftest stale=%.0f%%: suspects %.0f%% -> %s\n", 100*$stale, 100*$frac, ($ok ?? 'ok' !! 'FAIL');
        $failures++ unless $ok;
        if $expect-many && !%a<zigzags> { say '  FAIL: expected jump-and-return pairs'; $failures++; }
        $path.IO.unlink if $path.IO.e;
    }
    $tmp.rmdir if $tmp.e;
    $failures;
}

my $do-selftest = @*ARGS.first(* eq '--selftest').defined;
my @args = @*ARGS.grep(* ne '--selftest');
if $do-selftest { exit(selftest() ?? 1 !! 0); }
die "usage: $*PROGRAM [--selftest] trace.csv\n" unless @args;
my @drags = split-drags(load-trace(@args[0]));
die "no complete drag in the trace (needs a press ... release)\n" unless @drags;
for @drags.kv -> $i, $drag { report($i + 1, $drag); }
