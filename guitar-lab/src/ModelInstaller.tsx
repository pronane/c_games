import { useEffect, useRef, useState } from "react";
import { Download, Upload } from "lucide-react";
import { api, type Health } from "./engineApi";

type Progress = {
  status: string;
  bytes: number;
  total: number;
  error: string | null;
};

type Props = {
  separation: Health["models"]["separation"];
  onInstalled: () => Promise<void>;
};
export default function ModelInstaller({ separation, onInstalled }: Props) {
  const [working, setWorking] = useState(false);
  const [error, setError] = useState("");
  const [accepted, setAccepted] = useState(false);
  const [progress, setProgress] = useState<Progress | null>(null);
  const input = useRef<HTMLInputElement>(null);
  const canDownload = !!separation.download_supported;
  const canUpload = !!separation.installation_supported;

  useEffect(() => {
    if (!progress || progress.status !== "downloading") return;
    const timer = window.setInterval(async () => {
      try {
        const next = await api<Progress>("/api/models/separation/progress");
        setProgress(next);
        if (next.status === "done") await onInstalled();
        if (next.status === "error") setError(next.error || "Download failed.");
      } catch (e) {
        setError(e instanceof Error ? e.message : String(e));
      }
    }, 400);
    return () => window.clearInterval(timer);
  }, [progress, onInstalled]);

  async function install(file: File) {
    if (file.size !== 54_996_327) {
      setError(
        "Choose the actual 54,996,327-byte checkpoint. Git LFS pointers, archive files and HTML pages are not the model.",
      );
      return;
    }
    setWorking(true);
    setError("");
    try {
      const body = new FormData();
      body.set("checkpoint", file);
      await api("/api/models/separation", { method: "POST", body });
      await onInstalled();
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    } finally {
      setWorking(false);
      if (input.current) input.current.value = "";
    }
  }

  async function download() {
    if (!accepted) {
      setError("Read the licence note and tick the box before downloading.");
      return;
    }
    setWorking(true);
    setError("");
    try {
      const started = await api<Progress>("/api/models/separation/download", {
        method: "POST",
      });
      setProgress(started);
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    } finally {
      setWorking(false);
    }
  }

  if (separation.configured || (!canDownload && !canUpload)) return null;
  const pct =
    progress && progress.total
      ? Math.min(100, Math.round((100 * progress.bytes) / progress.total))
      : 0;
  return (
    <div className="model-installer">
      <h3>One-time guitar model setup</h3>
      <p>
        {separation.runtime_installed
          ? "The analysis engine is installed. The verified Demucs guitar-separation checkpoint is still missing."
          : "Install the Demucs/PyTorch runtime using the server setup instructions before using the model."}
      </p>
      <p>
        {separation.licence ||
          "The Demucs weights are provided only for scientific purposes and are not bundled with Guitar Lab."}{" "}
        {separation.licence_url && (
          <a href={separation.licence_url} target="_blank" rel="noreferrer">
            Licence note
          </a>
        )}
      </p>
      <p>
        Tab lessons, the tuner, play-along, recording and isolated-guitar
        comparison still work without this download. Full-band song breakdown
        needs the checkpoint.
      </p>
      {canDownload && (
        <label className="consent">
          <input
            type="checkbox"
            checked={accepted}
            onChange={(e) => setAccepted(e.target.checked)}
          />
          I understand these weights are for scientific purposes and I will use
          them only as those terms allow.
        </label>
      )}
      {progress && progress.status === "downloading" && (
        <div className="model-progress" role="progressbar" aria-valuenow={pct} aria-valuemin={0} aria-valuemax={100}>
          <div style={{ width: `${pct}%` }} />
          <span>
            Downloading guitar model · {pct}% ({Math.round(progress.bytes / 1e6)} /{" "}
            {Math.round(progress.total / 1e6)} MB)
          </span>
        </div>
      )}
      <div className="model-install-actions">
        {canDownload && (
          <button
            className="primary"
            disabled={working || !separation.runtime_installed || progress?.status === "downloading"}
            onClick={download}
          >
            <Download size={14} />
            {progress?.status === "downloading"
              ? "Downloading & verifying model…"
              : "Download guitar model · 55 MB"}
          </button>
        )}
        {separation.download_url && (
          <a href={separation.download_url} target="_blank" rel="noreferrer">
            <Download size={14} /> Open checkpoint download · 55 MB
          </a>
        )}
        {canUpload && (
          <>
            <input
              ref={input}
              type="file"
              accept=".th"
              aria-label="Choose Demucs checkpoint"
              hidden
              onChange={(e) => e.target.files?.[0] && install(e.target.files[0])}
            />
            <button
              className="primary"
              disabled={working || !separation.runtime_installed}
              onClick={() => input.current?.click()}
            >
              <Upload size={14} />
              {working && progress?.status !== "downloading"
                ? "Uploading & verifying model…"
                : "Install downloaded checkpoint"}
            </button>
          </>
        )}
      </div>
      <small>
        File: 5c90dfd2-34c22ccb.th · six-source model with a dedicated guitar
        output. Successful integrity verification enables full-band submissions;
        inference still needs a first-run test. Riley, GAPS and YourMT3+
        checkpoints download from Hugging Face the first time those detectors
        are used.
      </small>
      {error && (
        <p role="alert" className="error">
          {error}
        </p>
      )}
    </div>
  );
}
