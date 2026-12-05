//! F3: the heat verdict of `policy/thermal.rs` for C++.

use super::ffi_guard;
use crate::policy::thermal::{self, HeatVerdict, ThermalCounts};

/// 0 no data, 1 none, 2 heat, 3 performance limited. `out_fraction` (may be null) gets the fraction the verdict rests on.
/// A panic answers "no data" with fraction 0: the report then claims nothing.
#[no_mangle]
pub extern "C" fn vf_rust_thermal_verdict(
    samples: u32,
    passive_limited: u32,
    perf_limited_no_thermal: u32,
    has_thermal_zone: bool,
    out_fraction: *mut f64,
) -> u8 {
    let (verdict, fraction) = ffi_guard((HeatVerdict::NoData, 0.0), || {
        thermal::heat_verdict(ThermalCounts { samples, passive_limited, perf_limited_no_thermal, has_thermal_zone })
    });
    if !out_fraction.is_null() {
        // SAFETY: the caller passes a valid, writable f64 (see rust_bridge.h).
        unsafe { *out_fraction = fraction };
    }
    verdict as u8
}
