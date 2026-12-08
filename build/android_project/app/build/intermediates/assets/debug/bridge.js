
(function () {
  'use strict';
  if (window.top !== window || !window.AndroidNative || window.Android) return;

  var maxBytes = 16 * 1024 * 1024;
  function send(action, data, name, mime) {
    window.AndroidNative.postMessage(JSON.stringify({
      action: action, data: String(data), name: name, mime: mime
    }));
  }

  function fetchDownload(url, name) {
    return fetch(url)
      .then(function (response) { return response.blob(); })
      .then(function (blob) {
        if (blob.size > maxBytes) {
          Android.showToast('The file is too large');
          return;
        }
        var reader = new FileReader();
        reader.onload = function () {
          send('base64', reader.result, name, blob.type);
        };
        reader.onerror = function () { Android.showToast('Could not read the download'); };
        reader.readAsDataURL(blob);
      })
      .catch(function () { Android.showToast('Download failed'); });
  }

  window.Android = {
    downloadBase64: function (data, name, mime) {
      if (/^data:/i.test(data)) {
        var header = data.split(',', 1)[0];
        if (!/;base64$/i.test(header)) return fetchDownload(data, name);
        if (!mime) mime = header.slice(5).split(';', 1)[0];
      }
      send('base64', data, name, mime);
    },
    downloadText: function (data, name, mime) { send('text', data, name, mime); },
    openPreview: function (html) { send('preview', html); },
    showToast: function (message) { send('toast', message); },
    fetchDownload: fetchDownload
  };

  var originalOpen = window.open;
  window.open = function (url, target, features) {
    if (!url || url === 'about:blank') {
      var captured = '';
      return {
        document: {
          write: function (html) { captured += html; },
          writeln: function (html) { captured += html + '\n'; },
          close: function () { Android.openPreview(captured); }
        },
        close: function () {}
      };
    }
    if (String(url).indexOf('blob:') === 0) {
      fetch(url).then(function (response) { return response.text(); })
        .then(function (html) { Android.openPreview(html); })
        .catch(function () { Android.showToast('Could not open preview'); });
      return null;
    }
    return originalOpen.call(window, url, target, features);
  };

  document.addEventListener('click', function (event) {
    var target = event.target;
    var node = target.closest && target.closest('a[download]');
    if (!node || !/^(blob:|data:)/i.test(node.href)) return;
    event.preventDefault();
    fetchDownload(node.href, node.getAttribute('download') || 'download');
  }, true);

  var origAnchorClick = HTMLAnchorElement.prototype.click;
  HTMLAnchorElement.prototype.click = function () {
    if (!this.isConnected && this.hasAttribute('download') && /^(blob:|data:)/i.test(this.href || '')) {
      fetchDownload(this.href, this.getAttribute('download') || 'download');
      return;
    }
    return origAnchorClick.apply(this, arguments);
  };
})();
