//! F3: did the session run hot, or was it held back for another reason? Pure decision over the counters the daemon
//! polls once per cycle while a game runs (`windows/thermal_counters.cpp`).

/// Share of samples that must show a limit before the report names it.
// provisional: se fija con la sesión real de Octopath (docs/measurements)
pub const HEAT_FRACTION_THRESHOLD: f64 = 0.10;

/// What one session's polling counted.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct ThermalCounts {
    pub samples: u32,
    /// Samples where the firmware cooled passively (a thermal zone below 100 % or a throttle reason).
    pub passive_limited: u32,
    /// Samples where the CPU ran below 100 % of its performance with no thermal signal (power cap, STAPM, battery).
    pub perf_limited_no_thermal: u32,
    pub has_thermal_zone: bool,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[repr(u8)]
pub enum HeatVerdict {
    NoData = 0,
    None = 1,
    Heat = 2,
    PerfLimited = 3,
}

/// The verdict and its fraction: of the passive-limited samples for `Heat`, of the performance-limited ones for
/// `PerfLimited`, and the larger of the two (below the threshold) for `None`; 0 for `NoData`.
pub fn heat_verdict(c: ThermalCounts) -> (HeatVerdict, f64) {
    if c.samples == 0 {
        return (HeatVerdict::NoData, 0.0);
    }
    let total = f64::from(c.samples);
    // Without a thermal zone there is no thermal evidence, so a stray passive count must not claim heat.
    let passive = if c.has_thermal_zone { f64::from(c.passive_limited.min(c.samples)) / total } else { 0.0 };
    let perf = f64::from(c.perf_limited_no_thermal.min(c.samples)) / total;
    if passive >= HEAT_FRACTION_THRESHOLD {
        (HeatVerdict::Heat, passive)
    } else if perf >= HEAT_FRACTION_THRESHOLD {
        (HeatVerdict::PerfLimited, perf)
    } else {
        (HeatVerdict::None, passive.max(perf))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn counts(samples: u32, passive: u32, perf: u32, zone: bool) -> ThermalCounts {
        ThermalCounts { samples, passive_limited: passive, perf_limited_no_thermal: perf, has_thermal_zone: zone }
    }

    #[test]
    fn verdict_table() {
        let rows: [(&str, ThermalCounts, HeatVerdict, f64); 9] = [
            ("no data", counts(0, 0, 0, true), HeatVerdict::NoData, 0.0),
            ("no data ignores stray counts", counts(0, 5, 5, true), HeatVerdict::NoData, 0.0),
            ("nothing limited", counts(100, 0, 0, true), HeatVerdict::None, 0.0),
            ("exactly at the threshold is heat", counts(100, 10, 0, true), HeatVerdict::Heat, 0.10),
            ("just under the threshold is none", counts(100, 9, 9, true), HeatVerdict::None, 0.09),
            ("heat beats a performance limit", counts(100, 20, 60, true), HeatVerdict::Heat, 0.20),
            ("battery: only performance limited", counts(100, 0, 40, true), HeatVerdict::PerfLimited, 0.40),
            ("no thermal zone, performance limited", counts(50, 0, 25, false), HeatVerdict::PerfLimited, 0.50),
            ("no thermal zone never claims heat", counts(10, 10, 0, false), HeatVerdict::None, 0.0),
        ];
        for (name, c, want, fraction) in rows {
            let (got, f) = heat_verdict(c);
            assert_eq!(got, want, "{name}");
            assert!((f - fraction).abs() < 1e-9, "{name}: fraction {f}");
        }
    }

    #[test]
    fn counts_above_the_sample_total_do_not_exceed_one() {
        let (v, f) = heat_verdict(counts(4, u32::MAX, 0, true));
        assert_eq!(v, HeatVerdict::Heat);
        assert!((f - 1.0).abs() < 1e-9);
    }
}
