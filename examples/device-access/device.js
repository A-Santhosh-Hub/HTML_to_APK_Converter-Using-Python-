const byId = (id) => document.getElementById(id);
const video = byId("viewfinder");
const mediaStatus = byId("media");
const previewUrls = new Set();
let stream;
let requestInProgress = false;

function clearPreviews() {
  for (const url of previewUrls) URL.revokeObjectURL(url);
  previewUrls.clear();
  byId("previews").replaceChildren();
}

function displayFiles(event) {
  clearPreviews();
  const files = Array.from(event.target.files);
  byId("files").textContent = files.length
    ? files.map((file) => file.name + " (" + file.size + " bytes)").join(", ")
    : "No files selected";
  for (const file of files) {
    if (!file.type.startsWith("image/")) continue;
    const url = URL.createObjectURL(file);
    previewUrls.add(url);
    const image = document.createElement("img");
    image.src = url;
    image.alt = file.name;
    byId("previews").append(image);
  }
}

function stopCapture() {
  if (stream) {
    for (const track of stream.getTracks()) track.stop();
    stream = undefined;
  }
  video.srcObject = null;
  video.hidden = true;
}

async function startCapture(kind) {
  if (requestInProgress) return;
  requestInProgress = true;
  stopCapture();
  try {
    if (!navigator.mediaDevices) throw new Error("Media capture is unavailable");
    if (kind === "camera") {
      stream = await navigator.mediaDevices.getUserMedia({ video: true });
      video.srcObject = stream;
      video.hidden = false;
    } else {
      stream = await navigator.mediaDevices.getUserMedia({ audio: true });
    }
    mediaStatus.textContent = kind + " active";
  } catch (error) {
    mediaStatus.textContent = error.name + ": " + error.message;
  } finally {
    requestInProgress = false;
  }
}

for (const id of ["images", "documents", "photo"]) {
  byId(id).addEventListener("change", displayFiles);
}
byId("camera").addEventListener("click", () => startCapture("camera"));
byId("microphone").addEventListener("click", () => startCapture("microphone"));
byId("stop").addEventListener("click", () => {
  stopCapture();
  mediaStatus.textContent = "Capture stopped";
});
window.addEventListener("pagehide", () => {
  clearPreviews();
  stopCapture();
});
byId("locate").addEventListener("click", () => {
  const status = byId("location");
  if (!navigator.geolocation) {
    status.textContent = "Location is unavailable";
    return;
  }
  status.textContent = "Waiting for location";
  navigator.geolocation.getCurrentPosition(
    ({ coords }) => {
      status.textContent = "Location received (accuracy " + Math.round(coords.accuracy) + " m)";
    },
    (error) => {
      status.textContent = "Location unavailable: " + error.message;
    },
    { enableHighAccuracy: byId("high-accuracy").checked, timeout: 15000 }
  );
});
