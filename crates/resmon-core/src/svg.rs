use serde::Serialize;
use std::f64::consts::PI;

#[derive(Debug, Clone, PartialEq, Serialize)]
#[serde(tag = "op", rename_all = "snake_case")]
pub enum PathOp {
    MoveTo {
        x: f32,
        y: f32,
    },
    LineTo {
        x: f32,
        y: f32,
    },
    CubicTo {
        x1: f32,
        y1: f32,
        x2: f32,
        y2: f32,
        x: f32,
        y: f32,
    },
    Close,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SvgError {
    InvalidViewBox,
    InvalidPath,
}

#[derive(Clone, Copy)]
struct ViewBox {
    min_x: f64,
    min_y: f64,
    width: f64,
    height: f64,
}

impl ViewBox {
    fn parse(s: &str) -> Result<Self, SvgError> {
        let vals: Vec<f64> = s
            .split(|c: char| c.is_ascii_whitespace() || c == ',')
            .filter(|t| !t.is_empty())
            .map(|t| t.parse::<f64>().map_err(|_| SvgError::InvalidViewBox))
            .collect::<Result<_, _>>()?;
        if vals.len() != 4 || !vals.iter().all(|v| v.is_finite()) {
            return Err(SvgError::InvalidViewBox);
        }
        if vals[2] <= 0.0 || vals[3] <= 0.0 {
            return Err(SvgError::InvalidViewBox);
        }
        Ok(Self {
            min_x: vals[0],
            min_y: vals[1],
            width: vals[2],
            height: vals[3],
        })
    }

    fn map(&self, x: f64, y: f64) -> (f32, f32) {
        let span = self.width.max(self.height);
        let pad_x = (span - self.width) * 0.5;
        let pad_y = (span - self.height) * 0.5;
        (
            ((x - self.min_x + pad_x) / span) as f32,
            ((y - self.min_y + pad_y) / span) as f32,
        )
    }
}

struct Parser<'a> {
    bytes: &'a [u8],
    pos: usize,
}

impl<'a> Parser<'a> {
    fn new(s: &'a str) -> Self {
        Self {
            bytes: s.as_bytes(),
            pos: 0,
        }
    }

    fn skip_ws_comma(&mut self) {
        while self.pos < self.bytes.len() {
            let b = self.bytes[self.pos];
            if b.is_ascii_whitespace() || b == b',' {
                self.pos += 1;
            } else {
                break;
            }
        }
    }

    fn next_cmd(&mut self) -> Option<u8> {
        self.skip_ws_comma();
        let &b = self.bytes.get(self.pos)?;
        if b.is_ascii_alphabetic() {
            self.pos += 1;
            Some(b)
        } else {
            None
        }
    }

    fn has_number(&mut self) -> bool {
        self.skip_ws_comma();
        matches!(
            self.bytes.get(self.pos),
            Some(b'0'..=b'9' | b'+' | b'-' | b'.')
        )
    }

    fn next_number(&mut self) -> Result<f64, SvgError> {
        self.skip_ws_comma();
        let start = self.pos;
        if matches!(self.bytes.get(self.pos), Some(b'+' | b'-')) {
            self.pos += 1;
        }
        let mut saw_digit = false;
        while matches!(self.bytes.get(self.pos), Some(b'0'..=b'9')) {
            saw_digit = true;
            self.pos += 1;
        }
        if matches!(self.bytes.get(self.pos), Some(b'.')) {
            self.pos += 1;
            while matches!(self.bytes.get(self.pos), Some(b'0'..=b'9')) {
                saw_digit = true;
                self.pos += 1;
            }
        }
        if !saw_digit {
            return Err(SvgError::InvalidPath);
        }
        let slice =
            std::str::from_utf8(&self.bytes[start..self.pos]).map_err(|_| SvgError::InvalidPath)?;
        let val = slice.parse::<f64>().map_err(|_| SvgError::InvalidPath)?;
        if !val.is_finite() {
            return Err(SvgError::InvalidPath);
        }
        Ok(val)
    }

    fn next_flag(&mut self) -> Result<bool, SvgError> {
        self.skip_ws_comma();
        match self.bytes.get(self.pos) {
            Some(b'0') => {
                self.pos += 1;
                Ok(false)
            }
            Some(b'1') => {
                self.pos += 1;
                Ok(true)
            }
            _ => Err(SvgError::InvalidPath),
        }
    }
}

#[allow(clippy::too_many_arguments)]
fn push_arc_as_cubics(
    ops: &mut Vec<PathOp>,
    vb: ViewBox,
    x1: f64,
    y1: f64,
    mut rx: f64,
    mut ry: f64,
    x_rot_deg: f64,
    large_arc: bool,
    sweep: bool,
    x2: f64,
    y2: f64,
) {
    if (x1 - x2).abs() < 1e-12 && (y1 - y2).abs() < 1e-12 {
        return;
    }
    rx = rx.abs();
    ry = ry.abs();
    if rx < 1e-12 || ry < 1e-12 {
        let (x, y) = vb.map(x2, y2);
        ops.push(PathOp::LineTo { x, y });
        return;
    }
    let phi = x_rot_deg.to_radians();
    let (sin_p, cos_p) = phi.sin_cos();
    let dx2 = (x1 - x2) * 0.5;
    let dy2 = (y1 - y2) * 0.5;
    let x1p = cos_p * dx2 + sin_p * dy2;
    let y1p = -sin_p * dx2 + cos_p * dy2;
    let (mut rx_sq, mut ry_sq) = (rx * rx, ry * ry);
    let lambda = (x1p * x1p) / rx_sq + (y1p * y1p) / ry_sq;
    if lambda > 1.0 {
        let s = lambda.sqrt();
        rx *= s;
        ry *= s;
        rx_sq = rx * rx;
        ry_sq = ry * ry;
    }
    let num = (rx_sq * ry_sq - rx_sq * y1p * y1p - ry_sq * x1p * x1p).max(0.0);
    let den = (rx_sq * y1p * y1p + ry_sq * x1p * x1p).max(1e-24);
    let sign = if large_arc == sweep { -1.0 } else { 1.0 };
    let coef = sign * (num / den).sqrt();
    let cxp = coef * (rx * y1p / ry);
    let cyp = coef * (-ry * x1p / rx);
    let cx = cos_p * cxp - sin_p * cyp + (x1 + x2) * 0.5;
    let cy = sin_p * cxp + cos_p * cyp + (y1 + y2) * 0.5;
    let angle = |ux: f64, uy: f64, vx: f64, vy: f64| -> f64 {
        (ux * vy - uy * vx).atan2(ux * vx + uy * vy)
    };
    let (ux, uy) = ((x1p - cxp) / rx, (y1p - cyp) / ry);
    let (vx, vy) = ((-x1p - cxp) / rx, (-y1p - cyp) / ry);
    let theta1 = angle(1.0, 0.0, ux, uy);
    let mut dtheta = angle(ux, uy, vx, vy);
    if !sweep && dtheta > 0.0 {
        dtheta -= 2.0 * PI;
    } else if sweep && dtheta < 0.0 {
        dtheta += 2.0 * PI;
    }
    let segs = ((dtheta.abs() / (PI * 0.5)).ceil() as usize).max(1);
    let seg_angle = dtheta / segs as f64;
    let alpha = (4.0 / 3.0) * (seg_angle * 0.25).tan();
    let to_xy = |t: f64| {
        let (st, ct) = t.sin_cos();
        let (px, py) = (rx * ct, ry * st);
        (cx + cos_p * px - sin_p * py, cy + sin_p * px + cos_p * py)
    };
    let to_d = |t: f64| {
        let (st, ct) = t.sin_cos();
        let (dx, dy) = (-rx * st, ry * ct);
        (cos_p * dx - sin_p * dy, sin_p * dx + cos_p * dy)
    };
    for i in 0..segs {
        let t0 = theta1 + i as f64 * seg_angle;
        let t1 = t0 + seg_angle;
        let (p0x, p0y) = to_xy(t0);
        let (d0x, d0y) = to_d(t0);
        let (p1x, p1y) = to_xy(t1);
        let (d1x, d1y) = to_d(t1);
        let (x1m, y1m) = vb.map(p0x + alpha * d0x, p0y + alpha * d0y);
        let (x2m, y2m) = vb.map(p1x - alpha * d1x, p1y - alpha * d1y);
        let (xm, ym) = vb.map(p1x, p1y);
        ops.push(PathOp::CubicTo {
            x1: x1m,
            y1: y1m,
            x2: x2m,
            y2: y2m,
            x: xm,
            y: ym,
        });
    }
}

pub fn compile_svg_path(d: &str, view_box: &str) -> Result<Vec<PathOp>, SvgError> {
    let vb = ViewBox::parse(view_box)?;
    let mut p = Parser::new(d);
    let mut ops = Vec::new();
    let (mut cx, mut cy) = (0.0f64, 0.0f64);
    let (mut sx, mut sy) = (0.0f64, 0.0f64);
    let (mut last_c2x, mut last_c2y) = (0.0f64, 0.0f64);
    let mut prev_was_cubic = false;
    let mut active_cmd = 0u8;

    loop {
        if let Some(c) = p.next_cmd() {
            active_cmd = c;
        } else if !p.has_number() {
            break;
        } else if active_cmd == 0 {
            return Err(SvgError::InvalidPath);
        } else if active_cmd == b'M' {
            active_cmd = b'L';
        } else if active_cmd == b'm' {
            active_cmd = b'l';
        }

        let rel = active_cmd.is_ascii_lowercase();
        let upper = active_cmd.to_ascii_uppercase();
        if !matches!(upper, b'C' | b'S') {
            prev_was_cubic = false;
        }
        match upper {
            b'M' => {
                let (mut x, mut y) = (p.next_number()?, p.next_number()?);
                if rel {
                    x += cx;
                    y += cy;
                }
                cx = x;
                cy = y;
                sx = x;
                sy = y;
                let (nx, ny) = vb.map(x, y);
                ops.push(PathOp::MoveTo { x: nx, y: ny });
                active_cmd = if rel { b'l' } else { b'L' };
            }
            b'L' => {
                let (mut x, mut y) = (p.next_number()?, p.next_number()?);
                if rel {
                    x += cx;
                    y += cy;
                }
                cx = x;
                cy = y;
                let (nx, ny) = vb.map(x, y);
                ops.push(PathOp::LineTo { x: nx, y: ny });
            }
            b'H' => {
                let mut x = p.next_number()?;
                if rel {
                    x += cx;
                }
                cx = x;
                let (nx, ny) = vb.map(cx, cy);
                ops.push(PathOp::LineTo { x: nx, y: ny });
            }
            b'V' => {
                let mut y = p.next_number()?;
                if rel {
                    y += cy;
                }
                cy = y;
                let (nx, ny) = vb.map(cx, cy);
                ops.push(PathOp::LineTo { x: nx, y: ny });
            }
            b'C' => {
                let (mut x1, mut y1) = (p.next_number()?, p.next_number()?);
                let (mut x2, mut y2) = (p.next_number()?, p.next_number()?);
                let (mut x, mut y) = (p.next_number()?, p.next_number()?);
                if rel {
                    x1 += cx;
                    y1 += cy;
                    x2 += cx;
                    y2 += cy;
                    x += cx;
                    y += cy;
                }
                cx = x;
                cy = y;
                last_c2x = x2;
                last_c2y = y2;
                prev_was_cubic = true;
                let (x1m, y1m) = vb.map(x1, y1);
                let (x2m, y2m) = vb.map(x2, y2);
                let (xm, ym) = vb.map(x, y);
                ops.push(PathOp::CubicTo {
                    x1: x1m,
                    y1: y1m,
                    x2: x2m,
                    y2: y2m,
                    x: xm,
                    y: ym,
                });
            }
            b'S' => {
                let (x1, y1) = if prev_was_cubic {
                    (2.0 * cx - last_c2x, 2.0 * cy - last_c2y)
                } else {
                    (cx, cy)
                };
                let (mut x2, mut y2) = (p.next_number()?, p.next_number()?);
                let (mut x, mut y) = (p.next_number()?, p.next_number()?);
                if rel {
                    x2 += cx;
                    y2 += cy;
                    x += cx;
                    y += cy;
                }
                cx = x;
                cy = y;
                last_c2x = x2;
                last_c2y = y2;
                prev_was_cubic = true;
                let (x1m, y1m) = vb.map(x1, y1);
                let (x2m, y2m) = vb.map(x2, y2);
                let (xm, ym) = vb.map(x, y);
                ops.push(PathOp::CubicTo {
                    x1: x1m,
                    y1: y1m,
                    x2: x2m,
                    y2: y2m,
                    x: xm,
                    y: ym,
                });
            }
            b'A' => {
                let rx = p.next_number()?;
                let ry = p.next_number()?;
                let x_rot = p.next_number()?;
                let large_arc = p.next_flag()?;
                let sweep = p.next_flag()?;
                let (mut x, mut y) = (p.next_number()?, p.next_number()?);
                if rel {
                    x += cx;
                    y += cy;
                }
                push_arc_as_cubics(&mut ops, vb, cx, cy, rx, ry, x_rot, large_arc, sweep, x, y);
                cx = x;
                cy = y;
            }
            b'Z' => {
                ops.push(PathOp::Close);
                cx = sx;
                cy = sy;
                active_cmd = 0;
            }
            _ => return Err(SvgError::InvalidPath),
        }
    }
    Ok(ops)
}

pub fn ui_icon(name: &str) -> Option<(&'static str, &'static str)> {
    let pair = match name {
        "gear" => (
            "M19.14 12.94a7.43 7.43 0 0 0 .05-.94 7.43 7.43 0 0 0-.05-.94l2.03-1.58a.5.5 0 0 0 .12-.64l-1.92-3.32a.5.5 0 0 0-.6-.22l-2.39.96a7.05 7.05 0 0 0-1.62-.94l-.36-2.54a.48.48 0 0 0-.48-.41h-3.84a.48.48 0 0 0-.48.41l-.36 2.54a7.05 7.05 0 0 0-1.62.94l-2.39-.96a.5.5 0 0 0-.6.22L2.74 8.87a.48.48 0 0 0 .12.64l2.03 1.58a7.43 7.43 0 0 0-.05.94 7.43 7.43 0 0 0 .05.94l-2.03 1.58a.5.5 0 0 0-.12.64l1.92 3.32a.5.5 0 0 0 .6.22l2.39-.96c.5.39 1.05.71 1.62.94l.36 2.54a.48.48 0 0 0 .48.41h3.84a.48.48 0 0 0 .48-.41l.36-2.54a7.05 7.05 0 0 0 1.62-.94l2.39.96a.5.5 0 0 0 .6-.22l1.92-3.32a.48.48 0 0 0-.12-.64l-2.03-1.58zM12 15.6A3.6 3.6 0 1 1 12 8.4a3.6 3.6 0 0 1 0 7.2z",
            "0 0 24 24",
        ),
        "refresh" => (
            "M17.65 6.35A7.95 7.95 0 0 0 12 4a8 8 0 1 0 7.73 10h-2.08A6 6 0 1 1 12 6c1.66 0 3.14.69 4.22 1.78L13 11h7V4l-2.35 2.35z",
            "0 0 24 24",
        ),
        "copy" => (
            "M16 1H4a2 2 0 0 0-2 2v14h2V3h12V1zm3 4H8a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h11a2 2 0 0 0 2-2V7a2 2 0 0 0-2-2zm0 16H8V7h11v14z",
            "0 0 24 24",
        ),
        "eye" => (
            "M12 4.5C7 4.5 2.73 7.61 1 12c1.73 4.39 6 7.5 11 7.5s9.27-3.11 11-7.5c-1.73-4.39-6-7.5-11-7.5zM12 17a5 5 0 1 1 0-10 5 5 0 0 1 0 10zm0-8a3 3 0 1 0 0 6 3 3 0 0 0 0-6z",
            "0 0 24 24",
        ),
        "eye_off" => (
            "M12 7a5 5 0 0 1 5 5c0 .65-.13 1.26-.36 1.83l2.92 2.92c1.51-1.26 2.7-2.89 3.43-4.75-1.73-4.39-6-7.5-11-7.5-1.4 0-2.74.25-3.98.7l2.16 2.16C10.74 7.13 11.35 7 12 7zM2 4.27l2.28 2.28.46.46A11.8 11.8 0 0 0 1 12c1.73 4.39 6 7.5 11 7.5 1.55 0 3.03-.3 4.38-.84l.42.42L19.73 22 21 20.73 3.27 3 2 4.27z",
            "0 0 24 24",
        ),
        "volume_off" => (
            "M16.5 12a4.5 4.5 0 0 0-2.5-4.03v2.21l2.45 2.45c.03-.2.05-.41.05-.63zm2.5 0c0 .94-.2 1.82-.54 2.64l1.51 1.51A8.8 8.8 0 0 0 21 12c0-4.28-2.99-7.86-7-8.77v2.06c2.89.86 5 3.54 5 6.71zM4.27 3L3 4.27 7.73 9H3v6h4l5 5v-6.73l4.25 4.25c-.67.52-1.42.93-2.25 1.18v2.06a8.99 8.99 0 0 0 3.69-1.81L19.73 21 21 19.73l-9-9L4.27 3zM12 4L9.91 6.09 12 8.18V4z",
            "0 0 24 24",
        ),
        "wrench" => (
            "M22.7 19l-9.1-9.1c.9-2.3.4-5-1.5-6.9-2-2-5-2.4-7.4-1.3L9 6 6 9 1.6 4.7C.4 7.1.9 10.1 2.9 12.1c1.9 1.9 4.6 2.4 6.9 1.5l9.1 9.1c.4.4 1 .4 1.4 0l2.3-2.3c.5-.4.5-1.1.1-1.4z",
            "0 0 24 24",
        ),
        "warning" => (
            "M1 21h22L12 2 1 21zm12-3h-2v-2h2v2zm0-4h-2v-4h2v4z",
            "0 0 24 24",
        ),
        "check" => (
            "M9 16.2L4.8 12l-1.4 1.4L9 19 21 7l-1.4-1.4L9 16.2z",
            "0 0 24 24",
        ),
        "play" => ("M8 5v14l11-7z", "0 0 24 24"),
        "pause" => ("M6 19h4V5H6v14zm8-14v14h4V5h-4z", "0 0 24 24"),
        "filter" => (
            "M10 18h4v-2h-4v2zM3 6v2h18V6H3zm3 7h12v-2H6v2z",
            "0 0 24 24",
        ),
        "layers" => (
            "M11.99 18.54l-7.37-5.73L3 14.07l9 7 9-7-1.63-1.27-7.38 5.74zM12 16l7.36-5.73L21 9l-9-7-9 7 1.63 1.27L12 16z",
            "0 0 24 24",
        ),
        "cpu" => (
            "M9 3v2H7a2 2 0 0 0-2 2v2H3v2h2v2H3v2h2v2a2 2 0 0 0 2 2h2v2h2v-2h2v2h2v-2h2a2 2 0 0 0 2-2v-2h2v-2h-2v-2h2V9h-2V7a2 2 0 0 0-2-2h-2V3h-2v2h-2V3H9zm8 14H7V7h10v10zm-8-8h6v6H9V9z",
            "0 0 24 24",
        ),
        _ => return None,
    };
    Some(pair)
}
