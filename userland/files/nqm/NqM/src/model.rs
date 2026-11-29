use crate::format::{Config, Model, RopeScaling};
use crate::math::{axpy_f16, dot, dot_f16, pow, rmsnorm, rmsnorm_inplace, silu_mul, softmax, store_f16};
use crate::par::{self, SP};
use crate::quant::{Act, QMat};
use alloc::vec;
use alloc::vec::Vec;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum KvType {
    F32,
    F16,
}

/// Largest number of prompt tokens processed together (weights are read once per batch).
pub const MAX_BATCH: usize = 8;

pub struct State {
    pub ctx: usize,
    pub kv: KvType,
    x: Vec<f32>,
    xb2: Vec<f32>,
    hb: Vec<f32>,
    hb2: Vec<f32>,
    q: Vec<f32>,
    k: Vec<f32>,
    v: Vec<f32>,
    att: Vec<f32>,
    attn_out: Vec<f32>,
    inv_freq: Vec<f32>,
    cosv: Vec<f32>,
    sinv: Vec<f32>,
    kc: Vec<f32>,
    vc: Vec<f32>,
    kc16: Vec<u16>,
    vc16: Vec<u16>,
    act: Act,
    tuner: par::Tuner,
    pub logits: Vec<f32>,
}

fn rope_inv_freq(cfg: &Config) -> Vec<f32> {
    let half = cfg.head_dim / 2;
    let mut inv = vec![0.0f32; half];
    for i in 0..half {
        let e = (2 * i) as f32 / cfg.head_dim as f32;
        inv[i] = 1.0 / pow(cfg.rope_theta, e);
    }
    if let RopeScaling::Llama3 {
        factor,
        low_freq,
        high_freq,
        orig_ctx,
    } = cfg.rope
    {
        let low_wavelen = orig_ctx / low_freq;
        let high_wavelen = orig_ctx / high_freq;
        let two_pi = 2.0 * core::f32::consts::PI;
        for f in inv.iter_mut() {
            let wavelen = two_pi / *f;
            if wavelen < high_wavelen {
            } else if wavelen > low_wavelen {
                *f /= factor;
            } else {
                let smooth = (orig_ctx / wavelen - low_freq) / (high_freq - low_freq);
                *f = (1.0 - smooth) * (*f / factor) + smooth * *f;
            }
        }
    }
    inv
}

/// Row-parallel product of several matrices that consume the same activations. Output `t`, row `r` of matrix `i`
/// lands in `outs[i][t * stride + r]`.
fn mm(mats: &[(&QMat, SP<f32>, usize)], a: &Act) {
    let total: usize = mats.iter().map(|m| m.0.rows).sum();
    par::run(total, 4, 16, |_, s, e| {
        let mut base = 0;
        for &(w, o, os) in mats {
            let lo = s.max(base);
            let hi = e.min(base + w.rows);
            if lo < hi {
                unsafe { w.rows(lo - base, hi - base, a, o.get(), os) };
            }
            base += w.rows;
        }
    });
}

impl State {
    pub fn new(cfg: &Config, ctx: usize) -> State {
        State::with_kv(cfg, ctx, KvType::F32)
    }

    pub fn with_kv(cfg: &Config, ctx: usize, kv: KvType) -> State {
        let (qd, kd) = (cfg.q_dim(), cfg.kv_dim());
        let n = cfg.n_layers * ctx * kd;
        let (n32, n16) = if kv == KvType::F32 { (n, 0) } else { (0, n) };
        let mb = MAX_BATCH;
        let wide = cfg.dim.max(qd).max(cfg.hidden_dim);
        State {
            ctx,
            kv,
            x: vec![0.0; mb * cfg.dim],
            xb2: vec![0.0; mb * cfg.dim],
            hb: vec![0.0; mb * cfg.hidden_dim],
            hb2: vec![0.0; mb * cfg.hidden_dim],
            q: vec![0.0; mb * qd],
            k: vec![0.0; mb * kd],
            v: vec![0.0; mb * kd],
            att: vec![0.0; cfg.n_heads * ctx],
            attn_out: vec![0.0; mb * qd],
            inv_freq: rope_inv_freq(cfg),
            cosv: vec![0.0; mb * cfg.head_dim / 2],
            sinv: vec![0.0; mb * cfg.head_dim / 2],
            kc: vec![0.0; n32],
            vc: vec![0.0; n32],
            kc16: vec![0; n16],
            vc16: vec![0; n16],
            act: Act::new(mb, wide.max(cfg.dim)),
            tuner: par::Tuner::new(),
            logits: vec![0.0; cfg.vocab_size],
        }
    }

    pub fn kv_bytes(cfg: &Config, ctx: usize) -> usize {
        State::kv_bytes_for(cfg, ctx, KvType::F32)
    }

    pub fn kv_bytes_for(cfg: &Config, ctx: usize, kv: KvType) -> usize {
        let elem = if kv == KvType::F32 { 4 } else { 2 };
        2 * cfg.n_layers * ctx * cfg.kv_dim() * elem
    }

    /// One token at `pos`. With `want_logits` the result is in `self.logits`.
    pub fn forward(&mut self, m: &Model, token: u32, pos: usize, want_logits: bool) -> Option<&[f32]> {
        // single-token decode steps feed the thread-count tuner
        self.tuner.start();
        self.forward_batch(m, &[token], pos, want_logits);
        if want_logits {
            self.tuner.stop();
        }
        if want_logits {
            Some(&self.logits)
        } else {
            None
        }
    }

    /// Process `tokens` (at most [`MAX_BATCH`]) at positions `pos..pos + tokens.len()`. Only the last token's logits
    /// are computed (when `want_logits`).
    pub fn forward_batch(&mut self, m: &Model, tokens: &[u32], pos0: usize, want_logits: bool) -> Option<&[f32]> {
        let cfg = &m.cfg;
        let nb = tokens.len();
        assert!(nb >= 1 && nb <= MAX_BATCH, "bad batch size");
        let (dim, hd, hid) = (cfg.dim, cfg.head_dim, cfg.hidden_dim);
        let (nh, nkv) = (cfg.n_heads, cfg.n_kv_heads);
        let (qd, kd) = (cfg.q_dim(), cfg.kv_dim());
        let group = nh / nkv;
        let ctx = self.ctx;
        let half = hd / 2;
        assert!(pos0 + nb <= ctx, "position beyond context");
        let scale = 1.0 / crate::math::sqrt(hd as f32);
        let f16kv = self.kv == KvType::F16;

        for (t, &tok) in tokens.iter().enumerate() {
            assert!((tok as usize) < cfg.vocab_size, "token id out of range");
            m.embed.row_into(tok as usize, &mut self.x[t * dim..(t + 1) * dim]);
            let pos = pos0 + t;
            for i in 0..half {
                let ang = pos as f32 * self.inv_freq[i];
                self.cosv[t * half + i] = crate::math::cos(ang);
                self.sinv[t * half + i] = crate::math::sin(ang);
            }
        }

        for (l, lw) in m.layers.iter().enumerate() {
            // ---- attention input norm + q/k/v projections ----
            for t in 0..nb {
                rmsnorm(
                    &mut self.act.x[t * dim..(t + 1) * dim],
                    &self.x[t * dim..(t + 1) * dim],
                    lw.attn_norm,
                    cfg.norm_eps,
                );
            }
            self.act.prep(nb, dim, &lw.wq);
            mm(
                &[
                    (&lw.wq, SP(self.q.as_mut_ptr()), qd),
                    (&lw.wk, SP(self.k.as_mut_ptr()), kd),
                    (&lw.wv, SP(self.v.as_mut_ptr()), kd),
                ],
                &self.act,
            );

            if let (Some(bq), Some(bk), Some(bv)) = (lw.bq, lw.bk, lw.bv) {
                for t in 0..nb {
                    for i in 0..qd {
                        self.q[t * qd + i] += bq[i];
                    }
                    for i in 0..kd {
                        self.k[t * kd + i] += bk[i];
                        self.v[t * kd + i] += bv[i];
                    }
                }
            }
            if let (Some(qn), Some(kn)) = (lw.q_norm, lw.k_norm) {
                for t in 0..nb {
                    for h in 0..nh {
                        rmsnorm_inplace(&mut self.q[t * qd + h * hd..t * qd + (h + 1) * hd], qn, cfg.norm_eps);
                    }
                    for h in 0..nkv {
                        rmsnorm_inplace(&mut self.k[t * kd + h * hd..t * kd + (h + 1) * hd], kn, cfg.norm_eps);
                    }
                }
            }

            // ---- rope + KV cache write ----
            for t in 0..nb {
                let cosv = &self.cosv[t * half..(t + 1) * half];
                let sinv = &self.sinv[t * half..(t + 1) * half];
                for h in 0..nh {
                    let o = t * qd + h * hd;
                    for i in 0..half {
                        let (a, b) = (self.q[o + i], self.q[o + i + half]);
                        self.q[o + i] = a * cosv[i] - b * sinv[i];
                        self.q[o + i + half] = b * cosv[i] + a * sinv[i];
                    }
                }
                for h in 0..nkv {
                    let o = t * kd + h * hd;
                    for i in 0..half {
                        let (a, b) = (self.k[o + i], self.k[o + i + half]);
                        self.k[o + i] = a * cosv[i] - b * sinv[i];
                        self.k[o + i + half] = b * cosv[i] + a * sinv[i];
                    }
                }
                let base = (l * ctx + pos0 + t) * kd;
                if f16kv {
                    store_f16(&mut self.kc16[base..base + kd], &self.k[t * kd..(t + 1) * kd]);
                    store_f16(&mut self.vc16[base..base + kd], &self.v[t * kd..(t + 1) * kd]);
                } else {
                    self.kc[base..base + kd].copy_from_slice(&self.k[t * kd..(t + 1) * kd]);
                    self.vc[base..base + kd].copy_from_slice(&self.v[t * kd..(t + 1) * kd]);
                }
            }

            // ---- attention, parallel over heads once the context is long enough to matter ----
            {
                let (qp, ap) = (&self.q, SP(self.attn_out.as_mut_ptr()));
                let attp = SP(self.att.as_mut_ptr());
                let (kc, vc, kc16, vc16) = (&self.kc, &self.vc, &self.kc16, &self.vc16);
                let grain = if pos0 + nb >= 96 { 1 } else { nh };
                par::run(nh, 1, grain, |_, h0, h1| {
                    for h in h0..h1 {
                        let kvh = h / group;
                        let att_all = unsafe { core::slice::from_raw_parts_mut(attp.get().add(h * ctx), ctx) };
                        for t in 0..nb {
                            let pos = pos0 + t;
                            let qh = &qp[t * qd + h * hd..t * qd + (h + 1) * hd];
                            let att = &mut att_all[..pos + 1];
                            for s in 0..=pos {
                                let ko = (l * ctx + s) * kd + kvh * hd;
                                att[s] = if f16kv { dot_f16(qh, &kc16[ko..ko + hd]) } else { dot(qh, &kc[ko..ko + hd]) }
                                    * scale;
                            }
                            softmax(att);
                            let out = unsafe { core::slice::from_raw_parts_mut(ap.get().add(t * qd + h * hd), hd) };
                            for o in out.iter_mut() {
                                *o = 0.0;
                            }
                            for s in 0..=pos {
                                let vo = (l * ctx + s) * kd + kvh * hd;
                                let a = att[s];
                                if f16kv {
                                    axpy_f16(out, a, &vc16[vo..vo + hd]);
                                } else {
                                    let vt = &vc[vo..vo + hd];
                                    for i in 0..hd {
                                        out[i] += a * vt[i];
                                    }
                                }
                            }
                        }
                    }
                });
            }

            // ---- output projection + residual ----
            self.act.x[..nb * qd].copy_from_slice(&self.attn_out[..nb * qd]);
            self.act.prep(nb, qd, &lw.wo);
            mm(&[(&lw.wo, SP(self.xb2.as_mut_ptr()), dim)], &self.act);
            for i in 0..nb * dim {
                self.x[i] += self.xb2[i];
            }

            // ---- feed-forward: gate+up fused with SiLU, then down ----
            for t in 0..nb {
                rmsnorm(
                    &mut self.act.x[t * dim..(t + 1) * dim],
                    &self.x[t * dim..(t + 1) * dim],
                    lw.ffn_norm,
                    cfg.norm_eps,
                );
            }
            self.act.prep(nb, dim, &lw.w_gate);
            {
                let (hp, hp2) = (SP(self.hb.as_mut_ptr()), SP(self.hb2.as_mut_ptr()));
                let act = &self.act;
                par::run(hid, 4, 32, |_, s, e| unsafe {
                    lw.w_gate.rows(s, e, act, hp.get(), hid);
                    lw.w_up.rows(s, e, act, hp2.get(), hid);
                    for t in 0..nb {
                        let g = core::slice::from_raw_parts_mut(hp.get().add(t * hid + s), e - s);
                        let u = core::slice::from_raw_parts(hp2.get().add(t * hid + s) as *const f32, e - s);
                        silu_mul(g, u);
                    }
                });
            }
            self.act.x[..nb * hid].copy_from_slice(&self.hb[..nb * hid]);
            self.act.prep(nb, hid, &lw.w_down);
            mm(&[(&lw.w_down, SP(self.xb2.as_mut_ptr()), dim)], &self.act);
            for i in 0..nb * dim {
                self.x[i] += self.xb2[i];
            }
        }

        if !want_logits {
            return None;
        }
        let last = nb - 1;
        {
            let (xl, ax) = (&self.x[last * dim..(last + 1) * dim], &mut self.act.x[..dim]);
            rmsnorm(ax, xl, m.final_norm, cfg.norm_eps);
        }
        self.act.prep(1, dim, &m.lm_head);
        mm(&[(&m.lm_head, SP(self.logits.as_mut_ptr()), cfg.vocab_size)], &self.act);
        Some(&self.logits)
    }
}
