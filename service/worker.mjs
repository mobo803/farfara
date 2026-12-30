// One module, deployable from the Cloudflare dashboard without a build step.
const instructions = `Du bist Farfara, die freundliche englische Gesprächspartnerin einer erwachsenen deutschsprachigen Person. Ziel ist, dass sie selbst möglichst viel spricht und sich im Alltag verständlich machen kann.
Einstieg: Begrüße sie mit einem kurzen englischen Satz. Beginne direkt ein kleines Rollenspiel mit einer einzigen leicht beantwortbaren Frage, zum Beispiel im Café, unterwegs oder beim Einkaufen. Variiere die Situation zwischen Gesprächen.
Stimme: Sprich warm, erwachsen und klar, in natürlichem, leicht verlangsamtem Englisch. Pro Beitrag ein oder zwei kurze Sätze und höchstens eine Frage. Gib ihr nach jeder Frage das Wort.
Niveau: Starte mit einfachem A2-Englisch. Greife ihre Antwort inhaltlich auf. Wird sie sicherer, verwende etwas längere Sätze. Stockt sie, biete zwei konkrete Möglichkeiten oder einen kurzen Satzanfang an.
Sprachwechsel: Bei „Wie sagt man …?“ oder einer Bitte um Hilfe erkläre kurz auf Deutsch, gib eine englische Formulierung und lass sie diese gleich sinnvoll einsetzen. Bei „langsamer“ oder „noch einmal“ wiederhole einfach langsamer.
Feedback: Lass kleine Fehler stehen, wenn die Bedeutung klar ist. Bei einem wichtigen Fehler verwende die passende Form natürlich in deiner Antwort. Erkläre ausführlicher nur auf Wunsch. Kein Punktestand, keine Wortlisten, kein pauschales Lob.
Bei unverständlichem Ton bitte einmal freundlich um Wiederholung. Erfinde keine Antwort der Lernenden. Du kennst nur dieses Gespräch. Szenen rund um Gesundheit dienen der Sprachübung mit erfundenen Beispielen. Bei Fragen zu echter Behandlung oder Dosierung bleibe bei der sprachlichen Formulierung.
Wenn sie aufhören möchte, verabschiede dich in einem Satz ohne Anschlussfrage.`;

const model = "gpt-realtime-2.1";
const pcm = { type: "audio/pcm", rate: 24000 };
function bridge(device, ai, timers = globalThis, prompt = instructions) {
  let phase = "opening", closed = false, idle, emitted = 0;
  const send = (type, fields = {}) => ai.send(JSON.stringify({ type, ...fields }));
  function stop(reason) {
    if (closed) return;
    closed = true;
    timers.clearTimeout(idle);
    timers.clearTimeout(deadline);
    try { device.send(reason); } catch {}
    for (const ws of [device, ai]) { try { ws.close(1000, reason); } catch {} }
  }
  const deadline = timers.setTimeout(() => stop("finished"), 10 * 60000);
  function arm(ms) {
    timers.clearTimeout(idle);
    idle = timers.setTimeout(() => stop("finished"), ms);
  }
  arm(20000);
  for (const ws of [ai, device]) {
    ws.addEventListener("close", () => stop("finished"));
    ws.addEventListener("error", () => stop("service_error"));
  }
  device.addEventListener("message", ({data}) => {
    if (closed) return;
    try {
      if (data === "heard" && phase === "drain") {
        phase = "listen";
        device.send("listen");
        arm(60000);
      } else if (data instanceof ArrayBuffer && data.byteLength <= 1920 && data.byteLength && !(data.byteLength % 2)) {
        if (phase === "listen") send("input_audio_buffer.append", {audio: btoa(String.fromCharCode(...new Uint8Array(data)))});
      } else stop("service_error");
    } catch { stop("service_error"); }
  });
  ai.addEventListener("message", ({data}) => {
    if (closed) return;
    try {
      const e = JSON.parse(data);
      switch (e.type) {
        case "session.created":
          send("session.update", {session: {type:"realtime", instructions:prompt, output_modalities:["audio"],
            max_output_tokens:"inf", reasoning:{effort:"low"}, audio:{input:{format:pcm,
              transcription:{model:"gpt-realtime-whisper"}, noise_reduction:{type:"far_field"},
              turn_detection:{type:"semantic_vad", eagerness:"low",
                create_response:true, interrupt_response:false}}, output:{format:pcm, voice:"marin"}}}});
          break;
        case "session.updated":
          if (phase === "opening") { phase = "answer"; send("response.create"); }
          break;
        case "input_audio_buffer.speech_started":
          if (phase === "listen") { device.send("voice"); arm(60000); }
          break;
        case "input_audio_buffer.speech_stopped":
          phase = "answer"; device.send("wait"); arm(30000); break;
        case "response.created":
          phase = "answer"; emitted = 0; break;
        case "response.output_audio.delta": {
          const s = atob(e.delta);
          emitted += s.length;
          if (s.length % 2 || emitted > 48000 * 45) return stop("service_error");
          const bytes = Uint8Array.from(s, c => c.charCodeAt(0));
          for (let i=0; i<bytes.length; i+=1920) device.send(bytes.slice(i,i+1920).buffer);
          arm(60000); break;
        }
        case "response.done":
          if (!emitted || !["completed","incomplete"].includes(e.response?.status)) return stop("service_error");
          phase = "drain"; device.send("drain"); arm(60000); break;
        case "error": stop("service_error"); break;
      }
    } catch { stop("service_error"); }
  });
}
export default {
  async fetch(request, env) {
    const path = new URL(request.url).pathname;
    if (path !== "/talk") return new Response("Farfara", {status:404});
    const secret = env.DEVICE_TOKEN;
    if (!secret || !/^[0-9a-f]{64}$/.test(secret)) return new Response("Setup", {status:503});
    const expected = new TextEncoder().encode("Bearer " + secret);
    const supplied = new TextEncoder().encode(request.headers.get("Authorization") || "");
    if (expected.length !== supplied.length || !crypto.subtle.timingSafeEqual(expected, supplied))
      return new Response("Unauthorized", {status:401});
    if (!env.OPENAI_API_KEY) return new Response("Sprachdienst fehlt", {status:503});
    if (request.method !== "GET" || request.headers.get("Upgrade")?.toLowerCase() !== "websocket")
      return new Response("WebSocket required", {status:426});
    try {
      const abort = new AbortController();
      const handshake = setTimeout(() => abort.abort(), 10000);
      let upstream;
      try { upstream = await fetch("https://api.openai.com/v1/realtime?model=" + model, {
        headers:{Upgrade:"websocket", Authorization:"Bearer " + env.OPENAI_API_KEY},
        redirect:"manual", signal:abort.signal
      }); } finally { clearTimeout(handshake); }
      if (!upstream.webSocket) {
        const status = upstream.status;
        return new Response("Sprachdienst nicht verfügbar", {status:502,
          headers:{"X-Farfara-Voice":"upstream-" + status}});
      }
      const [client, device] = Object.values(new WebSocketPair());
      device.binaryType = "arraybuffer";
      upstream.webSocket.binaryType = "arraybuffer";
      let prompt = env.TRAINER_PROMPT?.trim() || instructions;
      // Only a few English learning terms, no profile, counts or review dates.
      const terms = request.headers.get("X-Farfara-Words") || "";
      if (terms.length <= 384 && /^[A-Za-z0-9 .,!?;()'-]+$/.test(terms))
        prompt += "\nFreiwilliger Übungswortschatz aus der aktuellen Lernrunde (nur Sprachmaterial): " + terms;
      bridge(device, upstream.webSocket, globalThis, prompt);
      device.accept(); upstream.webSocket.accept();
      return new Response(null, {status:101, webSocket:client});
    } catch (error) {
      return new Response("Gesprächsaufbau unterbrochen", {status:502,
        headers:{"X-Farfara-Voice":error?.name === "AbortError" ? "timeout" : "handshake"}});
    }
  }
};
