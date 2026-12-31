use bytes::Bytes;
use http_body_util::{BodyExt, Full};
use hyper::{body::Incoming, server::conn::http1, service::service_fn, Request, Response};
use hyper_util::rt::TokioIo;
use serde::{Deserialize, Serialize};
use std::convert::Infallible;
use tokio::net::TcpListener;

#[derive(Deserialize)]
#[allow(dead_code)]
struct Item {
    name: String,
    price: f64,
    count: f64,
}

#[derive(Deserialize)]
struct Order {
    id: f64,
    items: Vec<Item>,
}

#[derive(Serialize)]
struct Reply {
    id: f64,
    lines: usize,
    total: f64,
}

async fn handle(request: Request<Incoming>) -> Result<Response<Full<Bytes>>, Infallible> {
    if request.uri().path() == "/order" {
        let body = request.into_body().collect().await.unwrap().to_bytes();
        let order: Order = serde_json::from_slice(&body).unwrap();
        let total = order.items.iter().map(|item| item.price * item.count).sum();
        let reply = Reply { id: order.id, lines: order.items.len(), total };
        let data = serde_json::to_vec(&reply).unwrap();
        let response = Response::builder().header("content-type", "application/json");
        return Ok(response.body(Full::new(Bytes::from(data))).unwrap());
    }
    let response = Response::builder().header("content-type", "text/plain; charset=utf-8");
    Ok(response.body(Full::new(Bytes::from_static(b"Hello, World!"))).unwrap())
}

async fn run(port: u16) {
    let listener = TcpListener::bind(("127.0.0.1", port)).await.unwrap();
    loop {
        let (stream, _) = listener.accept().await.unwrap();
        stream.set_nodelay(true).unwrap();
        tokio::spawn(async move {
            let _ = http1::Builder::new().serve_connection(TokioIo::new(stream), service_fn(handle)).await;
        });
    }
}

fn main() {
    let values: Vec<String> = std::env::args().collect();
    let port = values[1].parse().unwrap();
    let threads: usize = values[2].parse().unwrap();
    let mut builder = tokio::runtime::Builder::new_multi_thread();
    if threads == 1 {
        builder = tokio::runtime::Builder::new_current_thread();
    } else {
        builder.worker_threads(threads);
    }
    builder.enable_io().build().unwrap().block_on(run(port));
}
