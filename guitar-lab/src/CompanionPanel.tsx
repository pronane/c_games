import { useEffect, useRef, useState } from "react";
import QRCode from "qrcode";
import {
  asState,
  concatChunks,
  createSession,
  lanInfo,
  pairingUrl,
  parseCompanionMessage,
  wsUrl,
  type IncomingTake,
  type TakeMeta,
} from "./companion";
import { currentState, deliverTake, dispatchCommand, onBus } from "./companionBus";

/** TV/PC pairing panel: short code + QR, then relays phone commands into the studio. */
export default function CompanionPanel() {
  const [code, setCode] = useState("");
  const [error, setError] = useState("");
  const [phones, setPhones] = useState(0);
  const [lan, setLan] = useState<string[]>([]);
  const [lanMode, setLanMode] = useState(false);
  const [https, setHttps] = useState(false);
  const [busy, setBusy] = useState(false);
  const ws = useRef<WebSocket | null>(null);
  const takeMeta = useRef<TakeMeta | null>(null);
  const takeChunks = useRef<ArrayBuffer[]>([]);

  const origin = typeof window !== "undefined" ? window.location.origin : "";
  const phoneLink = code ? pairingUrl(pickOrigin(origin, lan, https), code) : "";
  const [qr, setQr] = useState("");
  useEffect(() => {
    if (!phoneLink) {
      setQr("");
      return;
    }
    let cancelled = false;
    QRCode.toString(phoneLink, { type: "svg", margin: 1, width: 168, errorCorrectionLevel: "M" })
      .then((svg) => {
        if (!cancelled) setQr(svg);
      })
      .catch(() => {
        if (!cancelled) setQr("");
      });
    return () => {
      cancelled = true;
    };
  }, [phoneLink]);

  useEffect(() => {
    lanInfo()
      .then((info) => {
        setLan(info.addresses);
        setLanMode(info.lan_mode);
        setHttps(info.https);
      })
      .catch(() => {});
  }, []);

  useEffect(() => {
    return () => {
      ws.current?.close();
    };
  }, []);

  useEffect(() => {
    if (!code) return;
    return onBus(() => publish());
  }, [code]);

  function publish() {
    const socket = ws.current;
    if (!socket || socket.readyState !== WebSocket.OPEN) return;
    socket.send(JSON.stringify({ type: "state", ...currentState() }));
  }

  async function start() {
    setError("");
    setBusy(true);
    try {
      const session = await createSession();
      setCode(session.code);
      setLan(session.lan);
      setLanMode(session.lan_mode);
      setHttps(session.https);
      ws.current?.close();
      const socket = new WebSocket(wsUrl(window.location.origin, session.code, "host"));
      socket.binaryType = "arraybuffer";
      ws.current = socket;
      socket.onopen = () => publish();
      socket.onmessage = async (event) => {
        if (typeof event.data !== "string") {
          takeChunks.current.push(event.data as ArrayBuffer);
          return;
        }
        const msg = parseCompanionMessage(event.data);
        if (!msg) return;
        if (msg.type === "phone") setPhones(Number(msg.phones) || 0);
        if (msg.type === "command") {
          try {
            await dispatchCommand(msg as never);
            publish();
          } catch (e) {
            setError(e instanceof Error ? e.message : String(e));
          }
        }
        if (msg.type === "take-begin") {
          takeMeta.current = {
            mime: String(msg.mime || "audio/wav"),
            size: Number(msg.size) || 0,
            start: msg.start as number | null,
            end: msg.end as number | null,
            speed: msg.speed as number | null,
            fromBar: msg.fromBar as number | null,
            toBar: msg.toBar as number | null,
            surface: msg.surface as string | null,
          };
          takeChunks.current = [];
        }
        if (msg.type === "take-end" && takeMeta.current) {
          const bytes = concatChunks(takeChunks.current);
          const take: IncomingTake = { ...takeMeta.current, bytes, size: bytes.byteLength };
          takeMeta.current = null;
          takeChunks.current = [];
          try {
            await deliverTake(take);
            publish();
          } catch (e) {
            setError(e instanceof Error ? e.message : String(e));
          }
        }
        if (msg.type === "error") setError(String(msg.error || "Companion error"));
        if (msg.type === "state") asState(msg);
      };
      socket.onclose = () => {
        if (ws.current === socket) setPhones(0);
      };
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    } finally {
      setBusy(false);
    }
  }

  return (
    <section className="panel companion-panel" aria-labelledby="companion-title">
      <div className="eyebrow">PHONE COMPANION</div>
      <h2 id="companion-title">Use your phone as a remote or microphone</h2>
      <p className="panel-desc">
        Pair a phone on the same Wi-Fi. The TV keeps the play-along highway; the phone can start, stop, loop, change
        speed and pick a section. The phone can also record a take and send it here. The gamepad still works.
      </p>
      {!code ? (
        <button className="primary" disabled={busy} onClick={start}>
          {busy ? "Starting…" : "Show pairing code"}
        </button>
      ) : (
        <div className="companion-pair">
          <div>
            <p className="companion-code" aria-label="Pairing code">
              {code}
            </p>
            <p className="helper">
              On the phone open <b>{phoneLink}</b> or scan the code. {phones ? `${phones} phone connected.` : "Waiting for a phone."}
            </p>
            {!lanMode && (
              <p className="notice-strong">
                This session is only on this computer until you start Guitar Lab in LAN mode. See the Windows LAN notes.
              </p>
            )}
            {lanMode && (
              <p className="helper">
                Windows Firewall may ask to allow Guitar Lab (or Python) on private networks. Allow it so a phone on
                the same Wi-Fi can connect.
              </p>
            )}
            {lanMode && !https && (
              <p className="helper">
                LAN HTTP is enough for the remote. The phone microphone needs HTTPS: start with LAN HTTPS and open the
                https address.
              </p>
            )}
            {lan.length > 0 && (
              <p className="helper">
                Addresses: {lan.map((ip) => `${https ? "https" : "http"}://${ip}${window.location.port ? ":" + window.location.port : ""}`).join(" · ")}
              </p>
            )}
          </div>
          {qr && <div className="companion-qr" dangerouslySetInnerHTML={{ __html: qr }} />}
        </div>
      )}
      {error && (
        <p className="error" role="alert">
          {error}
        </p>
      )}
    </section>
  );
}

function pickOrigin(origin: string, lan: string[], https: boolean) {
  try {
    const url = new URL(origin);
    if (url.hostname === "localhost" || url.hostname === "127.0.0.1") {
      if (lan[0]) {
        url.hostname = lan[0];
        url.protocol = https ? "https:" : "http:";
      }
    }
    return url.origin;
  } catch {
    return origin;
  }
}
