// Browser side of RomProvider: asks for a ROM (or assets archive) with a file chooser over the page, and keeps it in
// an IDBFS-backed folder so it survives reloads. Nothing is sent anywhere: the file is read and
// stored locally, in this browser's IndexedDB storage.
//
// A picked file is staged in memory (pickedPath) until the engine has loaded it, and only then
// replaces the cached ROM, so a bad pick never loses a working one.
Module.romPicker = (function () {
  // Must match RomProvider::Poll
  var STATE = { WAITING: 0, CACHED: 1, PICKED: 2, IDLE: 3 };
  var state = STATE.WAITING;
  var cachePath = null;
  var pickedPath = null;
  var haveRom = false; // A ROM is running, so the picker can be cancelled
  var overlay = null;
  var changeButton = null;
  var exportButton = null;

  function exists(path) {
    try {
      FS.stat(path);
      return true;
    } catch (e) {
      return false;
    }
  }

  function remove(path) {
    if (exists(path)) {
      FS.unlink(path);
    }
  }

  function sync(populate, callback) {
    FS.syncfs(populate, function (err) {
      if (err) {
        console.warn("ROM cache sync failed:", err);
      }
      if (callback) {
        callback(err);
      }
    });
  }

  function makeButton(text, primary) {
    var button = document.createElement("label");
    button.style.cssText = "display:inline-block;margin:0 0.4em;padding:0.5em 1.2em;border-radius:4px;cursor:pointer;" +
      (primary ? "background:#eee;color:#222;font-weight:bold" : "border:1px solid #bbb;color:#eee");
    button.textContent = text;
    return button;
  }

  function hide() {
    overlay.style.display = "none";
  }

  function show(error) {
    if (!overlay) {
      overlay = document.createElement("div");
      overlay.style.cssText = "position:fixed;inset:0;display:flex;align-items:center;justify-content:center;" +
        "background:rgba(0,0,0,0.85);z-index:1000;font-family:sans-serif;color:#eee";

      var panel = document.createElement("div");
      panel.style.cssText = "max-width:30em;padding:1.5em 2em;background:#40246c;border:2px solid #ccc;" +
        "border-radius:6px;text-align:center;line-height:1.4";

      var prompt = document.createElement("p");
      prompt.style.marginTop = "0";
      prompt.textContent = "To play, choose your Landstalker ROM (any release), or an assets archive (.zip) made from one.";

      var note = document.createElement("p");
      note.style.cssText = "font-size:0.85em;opacity:0.8";
      note.textContent = "The file stays on this device: it is kept in this browser's storage, " +
        "so you only need to choose it once. It is not uploaded anywhere.";

      var errorText = document.createElement("p");
      errorText.className = "rom-picker-error";
      errorText.style.color = "#ff9090";

      var choose = makeButton("Choose file…", true);
      var input = document.createElement("input");
      input.type = "file";
      input.accept = ".bin,.md,.gen,.zip";
      input.style.display = "none";
      input.addEventListener("change", function () {
        var file = input.files[0];
        input.value = "";
        if (!file) {
          return;
        }
        file.arrayBuffer().then(function (buffer) {
          FS.writeFile(pickedPath, new Uint8Array(buffer));
          hide();
          state = STATE.PICKED;
        }, function (err) {
          show("Could not read that file: " + err);
        });
      });
      choose.appendChild(input);

      var cancel = makeButton("Cancel", false);
      cancel.className = "rom-picker-cancel";
      cancel.addEventListener("click", function () {
        hide();
        state = STATE.IDLE;
      });

      panel.appendChild(prompt);
      panel.appendChild(note);
      panel.appendChild(errorText);
      panel.appendChild(choose);
      panel.appendChild(cancel);
      overlay.appendChild(panel);
      document.body.appendChild(overlay);
    }
    overlay.querySelector(".rom-picker-error").textContent = error || "";
    overlay.querySelector(".rom-picker-cancel").style.display = haveRom ? "inline-block" : "none";
    overlay.style.display = "flex";
    state = STATE.WAITING;
  }

  function change() {
    if (state === STATE.IDLE) {
      show("");
    }
  }

  // "Change ROM", next to the page's other controls (the default Emscripten page has them in
  // #controls), or in a corner otherwise. Shown once a ROM is running.
  function showChangeButton() {
    if (!changeButton) {
      changeButton = document.createElement("input");
      changeButton.type = "button";
      changeButton.value = "Change ROM";
      changeButton.title = "Choose a different Landstalker ROM or assets archive";
      changeButton.addEventListener("click", change);
      var controls = document.getElementById("controls");
      if (controls) {
        controls.appendChild(changeButton);
      } else {
        changeButton.style.cssText = "position:fixed;top:0.5em;right:0.5em;z-index:999";
        document.body.appendChild(changeButton);
      }
    }
    changeButton.style.display = "";
    showExportButton();
  }

  // "Export assets": downloads the running game's assets as an assets archive (a ZIP file of
  // editable files), to change and load back with Change ROM. Making one from a ROM takes a moment.
  function exportAssets() {
    if (!Module.engineReady || typeof Module._dds520_export_archive !== "function" || exportButton.disabled) {
      return;
    }
    exportButton.disabled = true;
    exportButton.value = "Exporting...";
    // Let the page show that before the engine is busy
    setTimeout(function () {
      try {
        Module._dds520_export_archive();
      } finally {
        exportButton.disabled = false;
        exportButton.value = "Export assets";
      }
    }, 50);
  }

  function showExportButton() {
    if (!exportButton) {
      exportButton = document.createElement("input");
      exportButton.type = "button";
      exportButton.value = "Export assets";
      exportButton.title = "Download the game's assets as an archive of editable files, to load back with Change ROM";
      exportButton.addEventListener("click", exportAssets);
      if (changeButton.parentNode) {
        changeButton.parentNode.insertBefore(exportButton, changeButton.nextSibling);
      }
    }
    exportButton.style.display = "";
  }

  return {
    STATE: STATE,
    // Mount the cache folder and load it from IndexedDB; use the cached ROM, or ask for one
    start: function (cache, picked) {
      cachePath = cache;
      pickedPath = picked;
      var dir = cache.substring(0, cache.lastIndexOf("/"));
      FS.mkdirTree(dir);
      FS.mount(IDBFS, {}, dir);
      sync(true, function () {
        if (exists(cachePath)) {
          state = STATE.CACHED;
        } else {
          show("");
        }
      });
    },
    change: change,
    getState: function () {
      return state;
    },
    // The ROM loaded: a picked one replaces the cached ROM, written through to IndexedDB
    accept: function () {
      if (state === STATE.PICKED) {
        FS.writeFile(cachePath, FS.readFile(pickedPath));
        remove(pickedPath);
        sync(false, function (err) {
          if (!err) {
            console.log("Saved the file in this browser's storage");
          }
        });
      }
      haveRom = true;
      state = STATE.IDLE;
      showChangeButton();
    },
    // It didn't: drop it (from the cache too if that's where it came from) and ask again
    reject: function (error) {
      if (state === STATE.PICKED) {
        remove(pickedPath);
      } else if (state === STATE.CACHED) {
        remove(cachePath);
        sync(false);
      }
      show(error);
    }
  };
})();

// While the engine has text input on, SDL lets the browser act on most keys, so Page Up, Page Down,
// Home and End would scroll the page as well as reaching the game. Stop the browser acting on them
// (the engine still gets them), except while typing in one of the page's own controls. They type
// no text, so text input loses nothing.
(function () {
  var NAVIGATION_KEYS = { PageUp: true, PageDown: true, Home: true, End: true };
  window.addEventListener("keydown", function (event) {
    var target = event.target;
    var editing = target && (target.isContentEditable || /^(INPUT|TEXTAREA|SELECT)$/.test(target.tagName));
    if (NAVIGATION_KEYS[event.key] && !editing) {
      event.preventDefault();
    }
  }, true);
})();

// SDL takes every key pressed anywhere on the page, and stops the browser acting on some, the
// arrow keys among them: so typing in one of the page's own text fields would walk the player, and
// the arrow keys wouldn't move the cursor. SDL listens on the window, so stop key presses in a
// field at the document, on their way up. Only fields that use the keys: after clicking a button
// or a checkbox (which keep the focus), the keys should still play. Key releases still reach SDL,
// so a key held down in the game and let go in a field doesn't stay down.
(function () {
  var NOT_TYPED_IN = /^(button|checkbox|radio|submit|reset|image|file|color|hidden)$/i;
  document.addEventListener("keydown", function (event) {
    var target = event.target;
    if (!target) {
      return;
    }
    var typed_in = target.isContentEditable || target.tagName === "TEXTAREA" || target.tagName === "SELECT" ||
      (target.tagName === "INPUT" && !NOT_TYPED_IN.test(target.type));
    if (typed_in) {
      event.stopPropagation();
    }
  });
})();
