use std::collections::HashMap;
use std::fs::read_to_string;
use std::sync::{Arc, atomic::AtomicBool};
use std::time::Instant;
use tickrail_core::*;
use tickrail_oms::{FeeSchedule, Oms};
use tickrail_risk::{RiskEngine, RiskLimits};

enum Action {
    New(Side, Qty),
    Cancel,
    Exec(ExecKind),
}

struct Event {
    seq: u64,
    id: u64,
    action: Action,
}

struct Engine {
    risk: RiskEngine,
    oms: Oms,
}

impl Engine {
    fn new(limit: i64) -> Self {
        let limits = RiskLimits {
            max_order_qty: Qty(1000),
            max_position: limit,
            max_open_orders: 4096,
            max_orders_per_sec: u32::MAX,
            max_loss: f64::MAX,
            price_band_ticks: 10,
        };
        let instrument = Instrument {
            id: 1,
            symbol: "A".into(),
            price_decimals: 0,
            qty_decimals: 0,
        };
        let fees = FeeSchedule {
            maker_bps: 0.,
            taker_bps: 0.,
        };
        Self {
            risk: RiskEngine::new(limits, Arc::new(AtomicBool::new(false))),
            oms: Oms::new(&instrument, fees),
        }
    }

    fn apply(&mut self, event: &Event) -> &'static str {
        let Event {
            seq,
            id,
            ref action,
        } = *event;
        match *action {
            Action::New(side, qty) => {
                match self
                    .risk
                    .check_new(side, Price(100), qty, &self.oms, Some(100.), seq)
                {
                    Err(RejectReason::RiskMaxPosition) => return "reject",
                    Err(reason) => panic!("unexpected rejection at {seq}: {reason:?}"),
                    Ok(()) => {}
                }
                self.oms
                    .on_new_sent(id, side, Price(100), qty, TimeInForce::Gtc, seq);
                "accepted"
            }
            Action::Cancel => {
                self.oms.on_cancel_sent(id);
                "pending_cancel"
            }
            Action::Exec(kind) => {
                self.oms.on_exec(&ExecMsg {
                    ts: seq,
                    instrument: 1,
                    cl_id: id,
                    kind,
                });
                match kind {
                    ExecKind::Fill { leaves: Qty(0), .. } => "filled",
                    ExecKind::Fill { .. } => "partial",
                    ExecKind::Canceled => "released",
                    _ => unreachable!(),
                }
            }
        }
    }
}

fn read_trace(prefix: &str) -> (i64, Vec<Event>) {
    let market = read_to_string(format!("{prefix}.market")).unwrap();
    let mut fields = market.split_whitespace();
    assert_eq!((fields.next(), fields.next()), (Some("1"), Some("0")));
    let limit = fields.next().unwrap().parse::<i64>().unwrap() / 100;
    let trace = read_to_string(format!("{prefix}.trace")).unwrap();
    let oracle = read_to_string(format!("{prefix}.expected")).unwrap();
    assert_eq!(trace.lines().count(), oracle.lines().count());
    let mut verifier = Engine::new(limit);
    let mut remaining = HashMap::new();
    let mut events = Vec::new();
    for (line, want) in trace.lines().zip(oracle.lines()) {
        let mut f = line.split_whitespace();
        let seq = f.next().unwrap().parse().unwrap();
        let name = f.next().unwrap();
        let id = f.next().unwrap().parse().unwrap();
        assert_eq!(f.next(), Some("0"));
        let q: i64 = f.next().unwrap().parse().unwrap();
        let action = match name {
            "quote" | "hedge" => {
                remaining.insert(id, q.abs());
                Action::New(if q > 0 { Side::Buy } else { Side::Sell }, Qty(q.abs()))
            }
            "cancel" => Action::Cancel,
            "release" => Action::Exec(ExecKind::Canceled),
            "fill" => {
                let left = remaining.get_mut(&id).unwrap();
                *left -= q;
                Action::Exec(ExecKind::Fill {
                    price: Price(100),
                    qty: Qty(q),
                    leaves: Qty(*left),
                    liquidity: Liquidity::Taker,
                })
            }
            _ => panic!("bad event {line}"),
        };
        let event = Event { seq, id, action };
        let status = verifier.apply(&event);
        let oms = &verifier.oms;
        let x = oms.position;
        let leaves = oms.order(id).map_or(0, |order| order.leaves.0);
        let got = format!(
            "{status} {} {} {x} {} {leaves}",
            oms.open_orders(),
            x - oms.open_sell_qty,
            x + oms.open_buy_qty
        );
        assert_eq!(want, got, "event {line}");
        events.push(event);
    }
    (limit, events)
}

fn token(status: &str) -> u64 {
    status.as_bytes()[0] as u64 + status.len() as u64
}

fn replay(engine: &mut Engine, events: &[Event]) -> u64 {
    events.iter().map(|e| token(engine.apply(e))).sum()
}

fn load(engine: &mut Engine, events: &[Event], rate: u64) -> u64 {
    let n = events.len();
    let due: Vec<u64> = (0..n as u64).map(|i| i * 1_000_000_000 / rate).collect();
    let mut times = vec![0u64; n];
    let mut now = 0;
    let mut checksum = 0;
    let start = Instant::now();
    for (i, event) in events.iter().enumerate() {
        while now < due[i] {
            now = start.elapsed().as_nanos() as u64;
        }
        let status = engine.apply(event);
        now = start.elapsed().as_nanos() as u64;
        checksum += token(status);
        times[i] = now;
    }
    let mut arrived = 0;
    let mut peak = 0;
    for (i, time) in times.iter_mut().enumerate() {
        while arrived < n && due[arrived] <= *time {
            arrived += 1;
        }
        peak = peak.max(arrived - i - 1);
        *time -= due[i];
    }
    times.sort_unstable();
    println!("completion_ns,{now},{n}");
    println!("response_p50,{},{n}", times[(50 * n - 1) / 100]);
    println!("response_p99,{},{n}", times[(99 * n - 1) / 100]);
    println!("backlog,{peak},1\ndrops,0,1");
    checksum
}

fn main() {
    let args: Vec<_> = std::env::args().collect();
    let (limit, events) = read_trace(&args[1]);
    let count: u64 = args[3].parse().unwrap();
    assert!(count > 0);
    let expected = replay(&mut Engine::new(limit), &events);
    let mut checksum = 0;
    match args[2].as_str() {
        "speed" => {
            let mut ns = 0;
            for _ in 0..count {
                let mut engine = Engine::new(limit);
                let start = Instant::now();
                checksum += replay(&mut engine, &events);
                ns += start.elapsed().as_nanos();
                std::hint::black_box(&engine);
            }
            let n = events.len() as u64 * count;
            println!("ns_per_event,{},{n}", ns as f64 / n as f64);
            assert_eq!(expected * count, checksum);
        }
        "load" => {
            checksum = load(&mut Engine::new(limit), &events, count);
            assert_eq!(expected, checksum);
        }
        _ => panic!("expected speed or load"),
    }
    println!("checksum,{checksum},1");
}
