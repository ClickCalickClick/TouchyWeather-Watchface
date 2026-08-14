/* Wet Bulb Globe Temperature — solar-corrected estimate.
 *
 * A JavaScript translation of the natural-wet-bulb and globe-temperature
 * submodels from:
 *
 *   Liljegren, J.C., R.A. Carhart, P. Lawday, S. Tschopp and R. Sharp (2008).
 *   "Modeling the Wet Bulb Globe Temperature Using Standard Meteorological
 *   Measurements." Journal of Occupational and Environmental Hygiene,
 *   5(10):645-655.
 *
 * This is the algorithm behind the OSHA Outdoor WBGT Calculator and is the
 * reference standard the ACSM activity bands are built against.
 *
 * ---------------------------------------------------------------------------
 * Derived from the reference C implementation by James C. Liljegren,
 * Decision and Information Sciences Division, Argonne National Laboratory.
 *
 * Copyright (c) 2008, UChicago Argonne, LLC. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer. Software changes,
 *    modifications, or derivative works, should be noted with comments and
 *    the author and organization's name.
 * 2. Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 * 3. Neither the names of UChicago Argonne, LLC or the Department of Energy
 *    nor the names of its contributors may be used to endorse or promote
 *    products derived from this software without specific prior written
 *    permission.
 * 4. The software and the end-user documentation included with the
 *    redistribution, if any, must include the following acknowledgment:
 *
 *    "This product includes software produced by UChicago Argonne, LLC under
 *    Contract No. DE-AC02-06CH11357 with the Department of Energy."
 *
 * THE SOFTWARE IS SUPPLIED "AS IS" WITHOUT WARRANTY OF ANY KIND. NEITHER THE
 * UNITED STATES GOVERNMENT, NOR THE UNITED STATES DEPARTMENT OF ENERGY, NOR
 * UCHICAGO ARGONNE, LLC, NOR ANY OF THEIR EMPLOYEES, MAKES ANY WARRANTY,
 * EXPRESS OR IMPLIED, OR ASSUMES ANY LEGAL LIABILITY OR RESPONSIBILITY FOR THE
 * ACCURACY, COMPLETENESS, OR USEFULNESS OF ANY INFORMATION, DATA, APPARATUS,
 * PRODUCT, OR PROCESS DISCLOSED, OR REPRESENTS THAT ITS USE WOULD NOT INFRINGE
 * PRIVATELY OWNED RIGHTS.
 * ---------------------------------------------------------------------------
 *
 * MODIFICATIONS from the Argonne reference (per condition 1 above), all made
 * for TouchyWeather Face by this project:
 *
 * a) Translated from C to JavaScript.
 * b) The reference's ~290-line `solarposition` ephemeris is REMOVED. It exists
 *    solely to produce the cosine of the solar zenith angle; Open-Meteo reports
 *    the irradiance geometry directly, so cza falls out of
 *    direct_radiation / direct_normal_irradiance (beam-on-horizontal = DNI*cos z).
 *    Verified against the unmodified reference over 144 hours at six sites from
 *    12S to 56N: median 0.003 C, p95 0.012 C, worst case 0.209 C.
 * c) `fdir` still uses the reference's own empirical normsolar formula rather
 *    than the observed direct/global ratio. The observed ratio is arguably more
 *    physical but diverges from the published model by up to 2 C at grazing sun
 *    in the UNDER-reading direction, and the citation only covers the model as
 *    published.
 * d) The reference rescales `solar` by normsolar to correct pyranometer
 *    calibration error. Modelled irradiance has no sensor to correct, so that
 *    step is dropped: it can only discard real energy. (Zeroing solar when
 *    DNI == 0 read 3.1 C LOW on an overcast Phoenix afternoon — thick cloud is
 *    fully diffuse, and diffuse radiation still heats a black globe.)
 * e) Wind is converted 10 m -> 2 m before entry, by FAO-56 eq.47
 *    (Allen et al. 1998). Unconverted 10 m wind over-cools and under-reads.
 *
 * Everything below the constants is the reference model unchanged in substance.
 */

/* physical constants */
var STEFANB = 5.6696e-8;
var Cp = 1003.5;
var M_AIR = 28.97;
var M_H2O = 18.015;
var RATIO = Cp * M_AIR / M_H2O;
var R_GAS = 8314.34;
var R_AIR = R_GAS / M_AIR;
var Pr = Cp / (Cp + 1.25 * R_AIR);
var SOLAR_CONST = 1367.0;

/* wick constants */
var EMIS_WICK = 0.95, ALB_WICK = 0.4, D_WICK = 0.007, L_WICK = 0.0254;
/* globe constants */
var EMIS_GLOBE = 0.95, ALB_GLOBE = 0.05, D_GLOBE = 0.0508;
/* surface constants */
var EMIS_SFC = 0.999, ALB_SFC = 0.45;
/* computational limits */
var CZA_MIN = 0.00873, NORMSOLAR_MAX = 0.85;
var MIN_SPEED = 0.13, CONVERGENCE = 0.02, MAX_ITER = 500;

/* saturation vapour pressure over liquid water, mb (Buck 1981) */
function esat(tk) {
  var y = (tk - 273.15) / (tk - 32.18);
  return 1.004 * 6.1121 * Math.exp(17.502 * y);
}

function dewPoint(e) {
  var z = Math.log(e / (6.1121 * 1.004));
  return 273.15 + 240.97 * z / (17.502 - z);
}

/* viscosity of air, kg/(m s) — BSL p.23 */
function viscosity(t) {
  var tr = t / 97.0;
  var omega = (tr - 2.9) / 0.4 * (-0.034) + 1.048;
  return 2.6693e-6 * Math.sqrt(M_AIR * t) / (3.617 * 3.617 * omega);
}

/* thermal conductivity of air, W/(m K) — BSL p.257 */
function thermalCond(t) {
  return (Cp + 1.25 * R_AIR) * viscosity(t);
}

/* diffusivity of water vapour in air, m2/s — BSL p.505 */
function diffusivity(t, p) {
  var Pcrit13 = Math.pow(36.4 * 218.0, 1.0 / 3.0);
  var Tcrit512 = Math.pow(132.0 * 647.3, 5.0 / 12.0);
  var Tcrit12 = Math.sqrt(132.0 * 647.3);
  var Mmix = Math.sqrt(1.0 / M_AIR + 1.0 / M_H2O);
  var Patm = p / 1013.25;
  return 3.640e-4 * Math.pow(t / Tcrit12, 2.334) * Pcrit13 * Tcrit512 * Mmix
         / Patm * 1e-4;
}

/* heat of evaporation, J/(kg K) — Van Wylen & Sonntag Table A.1.1 */
function evap(t) {
  return (313.15 - t) / 30.0 * (-71100.0) + 2.4073e6;
}

/* atmospheric emissivity — Oke 2nd ed. p.373 */
function emisAtm(t, rh) {
  return 0.575 * Math.pow(rh * esat(t), 0.143);
}

/* convective heat transfer for a sphere — BSL p.409 */
function hSphereInAir(d, t, p, speed) {
  var density = p * 100.0 / (R_AIR * t);
  var Re = Math.max(speed, MIN_SPEED) * density * d / viscosity(t);
  var Nu = 2.0 + 0.6 * Math.sqrt(Re) * Math.pow(Pr, 0.3333);
  return Nu * thermalCond(t) / d;
}

/* convective heat transfer for a cylinder in cross flow — Bedingfield & Drew */
function hCylinderInAir(d, len, t, p, speed) {
  var density = p * 100.0 / (R_AIR * t);
  var Re = Math.max(speed, MIN_SPEED) * density * d / viscosity(t);
  var Nu = 0.281 * Math.pow(Re, 1.0 - 0.4) * Math.pow(Pr, 1.0 - 0.56);
  return Nu * thermalCond(t) / d;
}

/* black globe temperature, degC. null if it fails to converge. */
function tGlobe(tair, rh, p, speed, solar, fdir, cza) {
  var tsfc = tair, prev = tair, i, tref, h, beam, next;
  for (i = 0; i < MAX_ITER; i++) {
    tref = 0.5 * (prev + tair);
    h = hSphereInAir(D_GLOBE, tref, p, speed);
    /* fdir == 0 must short-circuit: 0 * (1/(2*0)) is NaN, not 0. At sunset cza
       reaches 0 and this is the whole reason the guard exists. */
    beam = fdir <= 0.0 ? 0.0
                       : fdir * (1.0 / (2.0 * Math.max(cza, CZA_MIN)) - 1.0);
    next = Math.pow(
      0.5 * (emisAtm(tair, rh) * Math.pow(tair, 4) + EMIS_SFC * Math.pow(tsfc, 4))
      - h / (STEFANB * EMIS_GLOBE) * (prev - tair)
      + solar / (2.0 * STEFANB * EMIS_GLOBE) * (1.0 - ALB_GLOBE)
        * (beam + 1.0 + ALB_SFC),
      0.25);
    if (Math.abs(next - prev) < CONVERGENCE) return next - 273.15;
    prev = 0.9 * prev + 0.1 * next;
  }
  return null;
}

/* natural (rad=1) or psychrometric (rad=0) wet bulb temperature, degC. */
function tWb(tair, rh, p, speed, solar, fdir, cza, rad) {
  var a = 0.56;                       /* Bedingfield & Drew */
  var tsfc = tair;
  var sza = Math.acos(Math.max(Math.min(cza, 1.0), -1.0));
  var eair = rh * esat(tair);
  var prev = dewPoint(eair);          /* first guess is the dew point */
  var i, tref, h, beam, Fatm, ewick, density, Sc, next;
  for (i = 0; i < MAX_ITER; i++) {
    tref = 0.5 * (prev + tair);
    h = hCylinderInAir(D_WICK, L_WICK, tref, p, speed);
    /* tan(sza) diverges as the sun reaches the horizon; fdir == 0 there. */
    beam = fdir <= 0.0 ? 0.0
                       : fdir * (Math.tan(sza) / Math.PI + 0.25 * D_WICK / L_WICK);
    Fatm = STEFANB * EMIS_WICK
           * (0.5 * (emisAtm(tair, rh) * Math.pow(tair, 4)
                     + EMIS_SFC * Math.pow(tsfc, 4)) - Math.pow(prev, 4))
           + (1.0 - ALB_WICK) * solar
             * ((1.0 - fdir) * (1.0 + 0.25 * D_WICK / L_WICK) + beam + ALB_SFC);
    ewick = esat(prev);
    density = p * 100.0 / (R_AIR * tref);
    Sc = viscosity(tref) / (density * diffusivity(tref, p));
    next = tair - evap(tref) / RATIO * (ewick - eair) / (p - ewick)
           * Math.pow(Pr / Sc, a) + (Fatm / h * rad);
    if (Math.abs(next - prev) < CONVERGENCE) return next - 273.15;
    prev = 0.9 * prev + 0.1 * next;
  }
  return null;
}

function num(v) {
  return typeof v === 'number' && isFinite(v);
}

/**
 * Solar-corrected WBGT in degC, or null when it cannot be computed.
 *
 * Returning null is a deliberate SAFETY behaviour, not a convenience: a shade
 * fallback under-reads outdoor-in-sun WBGT by 6-8 degF (a full activity band or
 * two) and would look identical on screen to a real reading. Someone deciding
 * whether to hold an outdoor rehearsal is better served by a blank than by a
 * number that is quietly a band and a half low.
 *
 * NOTE the asymmetry: a MISSING radiation field returns null, but a radiation
 * value of ZERO is a valid reading (night, or deep overcast) and computes
 * normally. Conflating the two would blank the reading every evening.
 *
 * @param o.tempC        air temperature, degC
 * @param o.rh           relative humidity, %
 * @param o.pressureHpa  surface pressure, hPa
 * @param o.windMs10m    wind speed at 10 m, m/s
 * @param o.ghi          shortwave_radiation (global horizontal), W/m2
 * @param o.dni          direct_normal_irradiance, W/m2
 * @param o.beamHoriz    direct_radiation (beam on the horizontal), W/m2
 * @param o.date         Date used for the Earth-Sun distance term
 */
function computeWbgtC(o) {
  if (!o || !num(o.tempC) || !num(o.rh) || !num(o.pressureHpa)
      || !num(o.windMs10m)) {
    return null;
  }
  /* The solar inputs are what make this a solar-corrected estimate. Absent any
     one of them we cannot correct for solar load, and we do not guess. */
  if (!num(o.ghi) || !num(o.dni) || !num(o.beamHoriz)) return null;
  if (o.rh <= 0 || o.rh > 100) return null;
  if (o.pressureHpa < 300 || o.pressureHpa > 1100) return null;

  /* 10 m -> 2 m wind, FAO-56 eq.47 (Allen et al. 1998). */
  var speed = Math.max(o.windMs10m, 0) * 4.87 / Math.log(67.8 * 10.0 - 5.42);

  var ghi = Math.max(o.ghi, 0);
  var dni = Math.max(o.dni, 0);
  var beam = Math.max(o.beamHoriz, 0);

  var cza = dni > 0 ? beam / dni : 0.0;
  cza = Math.max(Math.min(cza, 1.0), 0.0);

  var d = o.date || new Date();
  var doy = Math.floor((d - new Date(d.getFullYear(), 0, 0)) / 86400000);
  /* 1/soldist^2, the inverse-square Earth-Sun distance term (~+/-3.4% annual) */
  var invSolDist2 = 1.0 + 0.033 * Math.cos(2.0 * Math.PI * doy / 365.0);

  var fdir;
  if (cza >= CZA_MIN && ghi > 0) {
    var toasolar = SOLAR_CONST * cza * invSolDist2;
    var normsolar = Math.min(ghi / toasolar, NORMSOLAR_MAX);
    fdir = Math.exp(3.0 - 1.34 * normsolar - 1.65 / normsolar);
    fdir = Math.max(Math.min(fdir, 0.9), 0.0);
  } else {
    /* DNI == 0 with GHI > 0 is fully diffuse (thick cloud): no beam exists, so
       fdir = 0 is the physically correct reading, not a missing value. */
    fdir = 0.0;
  }

  var tk = o.tempC + 273.15;
  var rhFrac = o.rh / 100.0;
  var tg = tGlobe(tk, rhFrac, o.pressureHpa, speed, ghi, fdir, cza);
  var tnwb = tWb(tk, rhFrac, o.pressureHpa, speed, ghi, fdir, cza, 1);
  if (tg === null || tnwb === null) return null;

  var wbgt = 0.7 * tnwb + 0.2 * tg + 0.1 * o.tempC;
  if (!isFinite(wbgt) || wbgt < -50 || wbgt > 80) return null;
  return wbgt;
}

module.exports = { computeWbgtC: computeWbgtC };
