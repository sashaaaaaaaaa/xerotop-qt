#!/usr/bin/env perl
# Summarise a floating-bar drag recorded with XEROTOP_DRAG_TRACE (Perl port).
#
#   XEROTOP_DRAG_TRACE=/tmp/drag.csv xerotop-qt      # drag the bar, then quit
#   tools/analyze_drag_trace.pl /tmp/drag.csv
#   tools/analyze_drag_trace.pl --selftest

use strict;
use warnings;
use Getopt::Long qw(GetOptions);
use File::Temp qw(tempdir);
use File::Spec;
use POSIX ();

my @COLUMNS = qw(t_us kind ev_ms lx ly cx cy ax ay px py n);

sub load_trace {
    my ($path) = @_;
    open my $fh, '<', $path or die "cannot open $path: $!\n";
    my @rows;
    while (my $line = <$fh>) {
        chomp $line;
        next if $line eq '';
        my @v = split /,/, $line, -1;
        next if !@v || $v[0] eq 't_us';
        die "bad row in $path: $line\n" unless @v == @COLUMNS;
        my %r;
        @r{@COLUMNS} = @v;
        for my $k (@COLUMNS) { $r{$k} = int($r{$k}) if $k ne 'kind'; }
        push @rows, \%r;
    }
    close $fh;
    return \@rows;
}

sub split_drags {
    my ($rows) = @_;
    my (@drags, $current);
    for my $row (@$rows) {
        $current = [] if $row->{kind} eq 'press';
        push @$current, $row if defined $current;
        if ($row->{kind} eq 'release' && defined $current) {
            push @drags, $current;
            undef $current;
        }
    }
    push @drags, $current if defined($current) && @$current;
    return \@drags;
}

sub pct {
    my ($values, $q) = @_;
    return undef unless @$values;
    my @s = sort { $a <=> $b } @$values;
    my $idx = int($q * (@s - 1) + 0.5);
    $idx = $#s if $idx > $#s;
    return $s[$idx];
}

sub fmt_num {
    my ($v) = @_;
    # Match Python/Raku-style one-decimal formatting used in reports.
    return sprintf('%.1f', $v);
}

sub describe {
    my ($values, $scale, $unit) = @_;
    $scale //= 1; $unit //= 'ms';
    return 'n/a' unless @$values;
    my @v = map { $_ / $scale } @$values;
    my $max = (sort { $b <=> $a } @v)[0];
    return sprintf('p50 %.1f  p95 %.1f  max %.1f %s', pct(\@v, .5), pct(\@v, .95), $max, $unit);
}

sub median {
    my (@v) = sort { $a <=> $b } @_;
    return 0 unless @v;
    return $v[int(@v / 2)] if @v % 2;
    return ($v[@v/2 - 1] + $v[@v/2]) / 2;
}

sub median_excluding {
    my ($values, $index, $radius) = @_;
    $radius //= 3;
    my @window;
    my $lo = $index - $radius; $lo = 0 if $lo < 0;
    my $hi = $index + $radius; $hi = $#$values if $hi > $#$values;
    for my $i ($lo .. $hi) { push @window, $values->[$i] if $i != $index; }
    return median(@window);
}

sub classify_windows {
    my ($drag) = @_;
    my @events = grep { $_->{kind} eq 'margin' || $_->{kind} eq 'move' || $_->{kind} eq 'paint' } @$drag;
    my $press = $drag->[0];
    my @committed = ($press->{cx});
    my (@windows, $current);
    for my $r (@events) {
        if ($r->{kind} eq 'margin') {
            push @committed, $r->{px};
            $current = { t => $r->{t_us}, old => $committed[-2], new => $committed[-1], moves => [], paints => 0 };
            push @windows, $current;
        } elsif (defined $current && $r->{kind} eq 'move') {
            push @{$current->{moves}}, $r;
        } elsif (defined $current && $r->{kind} eq 'paint') {
            $current->{paints}++;
        }
    }
    my $previous;
    for my $k (0 .. $#windows) {
        my $w = $windows[$k];
        my @labels;
        for my $s (@{$w->{moves}}) {
            my $go = $w->{old} + $s->{lx};
            my $gn = $w->{new} + $s->{lx};
            my $stale;
            if (!defined $previous || abs($gn - $previous) <= abs($go - $previous)) {
                $previous = $gn; $stale = 0;
            } else {
                $previous = $go; $stale = 1;
            }
            push @labels, $stale;
        }
        $w->{newest_stale} = @labels ? $labels[-1] : undef;
        $w->{gap_ms} = $k + 1 <= $#windows ? ($windows[$k + 1]{t} - $w->{t}) / 1000 : undef;
    }
    return \@windows;
}

sub analyse {
    my ($drag) = @_;
    my @moves   = grep { $_->{kind} eq 'move' } @$drag;
    my @frames  = grep { $_->{kind} eq 'frame' } @$drag;
    my @paints  = grep { $_->{kind} eq 'paint' } @$drag;
    my @margins = grep { $_->{kind} eq 'margin' } @$drag;
    my %out = (
        duration_s => ($drag->[-1]{t_us} - $drag->[0]{t_us}) / 1e6,
        moves => scalar @moves, frames => scalar @frames, margins => scalar @margins,
    );
    $out{frame_ms} = [map { $frames[$_+1]{t_us} - $frames[$_]{t_us} } 0 .. $#frames-1];
    $out{samples_per_frame} = [map { $_->{n} } @frames];
    $out{paint_us} = [map { $_->{n} } @paints];
    my @ev = map { $moves[$_+1]{ev_ms} - $moves[$_]{ev_ms} } 0 .. $#moves-1;
    $out{event_gap_ms} = [grep { $_ >= 0 } @ev];
    my @paint_ends = map { $_->{t_us} } @paints;
    my @latency;
    for my $m (@margins) {
        for my $e (@paint_ends) { if ($e >= $m->{t_us}) { push @latency, $e - $m->{t_us}; last; } }
    }
    $out{margin_to_paint_us} = \@latency;

    if (@moves >= 3) {
        my ($travel_x, $travel_y) = (0, 0);
        for my $i (0 .. $#moves-1) {
            $travel_x += abs(($moves[$i+1]{cx} + $moves[$i+1]{lx}) - ($moves[$i]{cx} + $moves[$i]{lx}));
            $travel_y += abs(($moves[$i+1]{cy} + $moves[$i+1]{ly}) - ($moves[$i]{cy} + $moves[$i]{ly}));
        }
        my $axis = $travel_x >= $travel_y ? 'x' : 'y';
        my @pos = map { $_->{'c'.$axis} + $_->{'l'.$axis} } @moves;
        my @committed = map { $_->{'c'.$axis} } @moves;
        my @dP = map { $pos[$_+1] - $pos[$_] } 0 .. $#pos-1;
        my @dS = map { $committed[$_+1] - $committed[$_] } 0 .. $#committed-1;
        my ($steps, $suspects) = (0, 0);
        for my $i (0 .. $#dS) {
            my $step = $dS[$i];
            next if abs($step) < 2;
            $steps++;
            my $residual = $dP[$i] - median_excluding(\@dP, $i);
            $suspects++ if abs($residual) >= (2 > .5 * abs($step) ? 2 : .5 * abs($step));
        }
        my @commanded = map { abs($_) } grep { abs($_) >= 2 } @dS;
        my $threshold = 2;
        if (@commanded) { my $candidate = .5 * median(@commanded); $threshold = $candidate if $candidate > $threshold; }
        my @residuals = map { $dP[$_] - median_excluding(\@dP, $_) } 0 .. $#dP;
        my $zigzags = 0;
        for my $i (0 .. $#residuals-1) {
            $zigzags++ if abs($residuals[$i]) >= $threshold && abs($residuals[$i+1]) >= $threshold && $residuals[$i] * $residuals[$i+1] < 0;
        }
        @out{qw(axis steps suspects zigzags)} = ($axis, $steps, $suspects, $zigzags);

        my @cmd = map { $_->{'p'.$axis} } @margins;
        my $net = @cmd > 1 ? $cmd[-1] - $cmd[0] : 0;
        my $backward = 0;
        for my $i (0 .. $#cmd-1) { $backward++ if ($cmd[$i+1] - $cmd[$i]) * $net < 0; }
        $out{backward} = $backward;
        $out{commanded_steps} = @cmd > 0 ? @cmd - 1 : 0;
    }
    return \%out;
}

sub report {
    my ($index, $drag) = @_;
    my $a = analyse($drag);
    printf "drag %d: %.2fs, %d samples, %d frames, %d margin requests\n", $index, @$a{qw(duration_s moves frames margins)};
    print '  frame interval      ', describe($a->{frame_ms}, 1000, 'ms'), "\n";
    my @spf = @{$a->{samples_per_frame}};
    my $max_spf = 0; for (@spf) { $max_spf = $_ if $_ > $max_spf; }
    my $frames_none = scalar grep { $_ == 0 } @spf;
    printf "  samples per frame   p50 %.0f  max %d  (frames with none: %d)\n", (@spf ? pct(\@spf,.5) : 0), $max_spf, $frames_none;
    print '  pointer event gap   ', describe($a->{event_gap_ms}, 1, 'ms'), "\n";
    print '  paint time          ', describe($a->{paint_us}, 1000, 'ms'), "\n";
    print '  margin -> paint end ', describe($a->{margin_to_paint_us}, 1000, 'ms'), "\n";
    if (!exists $a->{steps}) { print "  too few samples to judge\n\n"; return; }
    my $jump_frac = $a->{steps} ? $a->{suspects} / $a->{steps} : 0;
    my $frac = $jump_frac;
    my @windows_for_verdict = grep { defined $_->{newest_stale} } @{classify_windows($drag)};
    if (@windows_for_verdict >= 20) {
        my $stale_n = scalar grep { $_->{newest_stale} } @windows_for_verdict;
        $frac = $stale_n / @windows_for_verdict;
    }
    printf "  stale-sample test (%s axis): %d of %d commanded steps (%.0f%%) were followed by a pointer jump matching the step; %d jump-and-return pairs\n", $a->{axis}, $a->{suspects}, $a->{steps}, 100*$jump_frac, $a->{zigzags};
    printf "  commanded steps against the drag direction: %d of %d\n", $a->{backward}, $a->{commanded_steps};
    my @windows = grep { defined $_->{newest_stale} && defined $_->{gap_ms} } @{classify_windows($drag)};
    if (@windows) {
        my $stale = scalar grep { $_->{newest_stale} } @windows;
        printf "  frames whose newest sample was relative to the OLD position: %d of %d (%.0f%%)   [continuity heuristic]\n", $stale, scalar(@windows), 100 * $stale / @windows;
        print "  by time from one margin request to the next (the frame spacing):\n";
        for my $bucket (["under 7 ms", 0, 7], ["7-10 ms", 7, 10], ["10-14 ms", 10, 14], ["over 14 ms", 14, 1e9]) {
            my ($name, $lo, $hi) = @$bucket;
            my @sel = grep { $_->{gap_ms} >= $lo && $_->{gap_ms} < $hi } @windows;
            if (@sel) {
                my $bad = scalar grep { $_->{newest_stale} } @sel;
                printf "    %10s: %4d frames, stale %4d (%.0f%%)\n", $name, scalar(@sel), $bad, 100 * $bad / @sel;
            }
        }
        my @plain = map { $_->{gap_ms} } grep { $_->{paints} <= 1 } @windows;
        my @extra = map { $_->{gap_ms} } grep { $_->{paints} > 1 } @windows;
        if (@plain && @extra) {
            printf "  frame spacing p50: %.1f ms when the step painted once, %.1f ms when something else also painted (%d such steps)\n", median(@plain), median(@extra), scalar(@extra);
        }
    }
    my $verdict;
    if ($frac >= 0.25) {
        $verdict = "MANY samples are relative to a surface position the app did not expect. Stale pairing is a major source of the shake.";
    } elsif ($frac >= 0.10) {
        $verdict = "Some stale pairing is present; it contributes but may not be the only cause.";
    } else {
        $verdict = "Stale pairing is rare in this recording. Look at frame pacing (frame interval, margin -> paint end) instead.";
    }
    print "  verdict: $verdict\n\n";
    return $frac;
}

# ---------------------------------------------------------------------------
# Self-test: synthetic traces from the control loop in the drag handler.
# Uses Python's random.Random-compatible MT19937 so --selftest matches Python.

sub _mt_init_genrand {
    my ($seed) = @_;
    my @mt = ($seed & 0xffffffff);
    for (my $i = 1; $i < 624; $i++) {
        my $prev = $mt[$i - 1];
        $mt[$i] = (1812433253 * ($prev ^ ($prev >> 30)) + $i) & 0xffffffff;
    }
    return \@mt;
}

sub _mt_init {
    my ($seed) = @_;
    # Match Python's random.Random seed(int): init_by_array([seed]).
    my $mt = _mt_init_genrand(19650218);
    my @key = ($seed & 0xffffffff);
    my ($i, $j) = (1, 0);
    my $k = 624;
    $k = scalar @key if @key > $k;
    for (my $n = 0; $n < $k; $n++) {
        $mt->[$i] = (($mt->[$i] ^ (($mt->[$i - 1] ^ ($mt->[$i - 1] >> 30)) * 1664525)) + $key[$j] + $j) & 0xffffffff;
        $i++; $j++;
        if ($i >= 624) { $mt->[0] = $mt->[623]; $i = 1; }
        $j = 0 if $j >= @key;
    }
    for (my $n = 0; $n < 623; $n++) {
        $mt->[$i] = (($mt->[$i] ^ (($mt->[$i - 1] ^ ($mt->[$i - 1] >> 30)) * 1566083941)) - $i) & 0xffffffff;
        $i++;
        if ($i >= 624) { $mt->[0] = $mt->[623]; $i = 1; }
    }
    $mt->[0] = 0x80000000;
    return { mt => $mt, index => 624 };
}

sub _mt_twist {
    my ($st) = @_;
    my $mt = $st->{mt};
    for (my $i = 0; $i < 624; $i++) {
        my $x = ($mt->[$i] & 0x80000000) | ($mt->[($i + 1) % 624] & 0x7fffffff);
        my $xa = $x >> 1;
        $xa ^= 0x9908b0df if $x & 1;
        $mt->[$i] = $mt->[($i + 397) % 624] ^ $xa;
    }
    $st->{index} = 0;
}

sub _mt_extract {
    my ($st) = @_;
    _mt_twist($st) if $st->{index} >= 624;
    my $y = $st->{mt}[$st->{index}++];
    $y ^= ($y >> 11);
    $y ^= ($y << 7) & 0x9d2c5680;
    $y ^= ($y << 15) & 0xefc60000;
    $y ^= ($y >> 18);
    return $y & 0xffffffff;
}

sub py_random {
    my ($st) = @_;
    # Python's random.Random.random(): (getrandbits(32) >> 5) * 67108864 + (getrandbits(32) >> 6)) / 9007199254740992
    my $a = _mt_extract($st) >> 5;
    my $b = _mt_extract($st) >> 6;
    return ($a * 67108864 + $b) / 9007199254740992;
}

sub synth {
    my ($path, $stale, $speed, $frames, $seed) = @_;
    $speed //= 12; $frames //= 300; $seed //= 3;
    my $rnd = _mt_init($seed);
    my $grab = 40;
    my $pointer = 500;
    my $surface = $pointer - $grab;
    my $previous = $surface;
    my @lines = ('t_us,kind,ev_ms,lx,ly,cx,cy,ax,ay,px,py,n');
    my $t = 0;
    push @lines, "$t,press,0,$grab,5,$surface,10,$surface,10,$surface,10,0";
    my $applied = $surface;
    my $local = 0;
    for (1 .. $frames) {
        $t += 16667;
        my $per_frame = 2;
        for my $k (0 .. $per_frame - 1) {
            $pointer += $speed / $per_frame;
            my $ref = py_random($rnd) < $stale ? $previous : $surface;
            $local = int(($pointer - $ref) + ($pointer - $ref >= 0 ? 0.5 : -0.5));
            my $tm = $t - 9000 + $k * 4000;
            push @lines, sprintf("%d,move,%d,%d,5,%d,10,%d,10,%d,10,%d", $tm, int($tm/1000), $local, $applied, $applied, $applied, $k+1);
        }
        my $target = $applied + ($local - $grab);
        push @lines, sprintf("%d,frame,0,%d,5,%d,10,%d,10,%d,10,%d", $t, $local, $applied, $applied, $target, $per_frame);
        push @lines, sprintf("%d,margin,0,0,0,%d,10,%d,10,%d,10,0", $t + 5, $target, $applied, $target);
        push @lines, sprintf("%d,paint,0,0,0,0,0,0,0,0,0,850", $t + 900);
        ($previous, $surface, $applied) = ($surface, $target, $target);
    }
    push @lines, sprintf("%d,release,0,%d,5,%d,10,%d,10,%d,10,0", $t + 20000, $local, $applied, $applied, $applied);
    open my $fh, '>', $path or die "cannot write $path: $!\n";
    print {$fh} join("\n", @lines), "\n";
    close $fh;
}

sub selftest {
    my $failures = 0;
    my $tmp = tempdir(CLEANUP => 1);
    for my $case ([0.0, 0], [0.3, 1]) {
        my ($stale, $expect_many) = @$case;
        my $path = File::Spec->catfile($tmp, "s$stale.csv");
        synth($path, $stale);
        my $drags = split_drags(load_trace($path));
        my $a = analyse($drags->[0]);
        my $frac = $a->{steps} ? $a->{suspects}/$a->{steps} : 0;
        my $ok = $expect_many ? $frac >= .15 : $frac < .05;
        printf "selftest stale=%.0f%%: suspects %.0f%% -> %s\n", 100*$stale, 100*$frac, $ok ? 'ok' : 'FAIL';
        $failures++ unless $ok;
        if ($expect_many && !$a->{zigzags}) { print "  FAIL: expected jump-and-return pairs\n"; $failures++; }
    }
    return $failures;
}

my ($trace, $do_selftest);
GetOptions('selftest' => \$do_selftest) or die "usage: $0 [--selftest] [trace.csv]\n";
$trace = shift @ARGV;
if ($do_selftest) { exit(selftest() ? 1 : 0); }
die "usage: $0 [--selftest] trace.csv\n" unless defined $trace;
my $drags = split_drags(load_trace($trace));
die "no complete drag in the trace (needs a press ... release)\n" unless @$drags;
report($_+1, $drags->[$_]) for 0 .. $#$drags;
