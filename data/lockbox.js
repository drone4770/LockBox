var values = {};
var document;

function init(documentparam) {
  document = documentparam;
}

function setCookie(cname, cvalue, exdays) {
  const d = new Date();
  d.setTime(d.getTime() + (exdays*24*60*60*1000));
  let expires = "expires="+ d.toUTCString();
  document.cookie = cname + "=" + cvalue + ";" + expires + ";path=/";
}

function getCookie(cname) {
  let name = cname + "=";
  let decodedCookie = decodeURIComponent(document.cookie);
  let ca = decodedCookie.split(';');
  for(let i = 0; i <ca.length; i++) {
    let c = ca[i];
    while (c.charAt(0) == ' ') {
      c = c.substring(1);
    }
    if (c.indexOf(name) == 0) {
      return c.substring(name.length, c.length);
    }
  }
  return "";
}

function startChaster() {
  var e, t = encodeURIComponent(document.getElementById("SharedLock").value);
  var p = document.getElementById("SharedLockP").value;
  var url = "chasterLock?sharedlock=" + t;
  if (p != "") {
    url += "&password=" + encodeURIComponent(p);
  }
  e = new XMLHttpRequest();
  e.open("GET", url, !0);
  e.onreadystatechange = function() {
    if (4 == e.readyState) {
      if (202 == e.status) {
        pollLockCreation("ChasterResult");
      } else {
        showResult("ChasterResult", e.responseText || "Request failed");
      }
    }
  };
  e.send();
}

// --- Self-lock from a template ------------------------------------------

var templates = [];
var selfLockFormLoaded = false;

function showResult(id, text) {
  var el = document.getElementById(id);
  if (el) el.textContent = text;
}

// Loads the templates and the configuration once, when the form is shown
function loadSelfLockForm() {
  if (selfLockFormLoaded) return;
  selfLockFormLoaded = true;
  fetch("getSharedLocks").then(r => r.json()).then(j => {
    templates = j.sharedLocks || [];
    var sel = document.getElementById("TemplateSelect");
    sel.innerHTML = "";
    templates.forEach(function(t, i) {
      var o = document.createElement("option");
      o.value = i;
      o.textContent = t.name;
      sel.appendChild(o);
    });
    if (templates.length == 0) {
      showResult("SelfLockResult", "No shared lock tagged \"Control\" (the list is refreshed every 10 minutes)");
    }
    templateChanged();
  }).catch(() => { selfLockFormLoaded = false; });
  fetch("config").then(r => r.json()).then(c => {
    document.getElementById("Keyholder").value = c.keyholder || "";
    document.getElementById("Permissions").value = c.permissions || "trusted_keyholder";
  }).catch(() => {});
}

// Pre-fills the duration with the minimum duration of the template
function templateChanged() {
  var t = templates[document.getElementById("TemplateSelect").value];
  if (!t || !t.minDuration) return;
  var s = Math.min(t.minDuration, 30 * 86400);
  document.getElementById("DurationDays").value = Math.floor(s / 86400);
  document.getElementById("DurationHours").value = Math.floor(s % 86400 / 3600);
  document.getElementById("DurationMinutes").value = Math.floor(s % 3600 / 60);
}

function startSelfLock() {
  var t = templates[document.getElementById("TemplateSelect").value];
  if (!t) {
    showResult("SelfLockResult", "Choose a template first");
    return;
  }
  var duration = (Number(document.getElementById("DurationDays").value) || 0) * 86400
      + (Number(document.getElementById("DurationHours").value) || 0) * 3600
      + (Number(document.getElementById("DurationMinutes").value) || 0) * 60;
  if (duration < 60 || duration > 30 * 86400) {
    showResult("SelfLockResult", "The duration must be between 1 minute and 30 days");
    return;
  }
  var end = new Date(Date.now() + duration * 1000);
  if (!confirm("Start \"" + t.name + "\" and lock until " + end.toLocaleString() + "?")) return;
  var body = {
    sharedLock: t._id,
    duration: duration,
    offerToKeyholder: document.getElementById("OfferToKeyholder").checked,
    permissions: document.getElementById("Permissions").value
  };
  var keyholder = document.getElementById("Keyholder").value.trim();
  if (keyholder != "") body.keyholder = keyholder;
  fetch("chasterSelfLock", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body)
  }).then(r => r.text().then(text => {
    if (r.status == 202) {
      pollLockCreation("SelfLockResult");
    } else {
      showResult("SelfLockResult", text || "Request failed");
    }
  })).catch(() => showResult("SelfLockResult", "Request failed"));
}

// Follows the lock creation done by the box in /getChasterInfo
function pollLockCreation(id) {
  var tries = 0;
  showResult(id, "Creating the lock...");
  var timer = setInterval(function() {
    if (++tries > 60) {
      clearInterval(timer);
      showResult(id, "No result after 2 minutes: check Chaster");
      return;
    }
    fetch("getChasterInfo").then(r => r.json()).then(info => {
      var lc = info.lockCreation || {};
      var ko = info.keyholderOffer || {};
      if (lc.status == "pending" || ko.status == "pending") return;
      clearInterval(timer);
      var text = lc.status == "ok" ? "Lock created" : "Lock creation failed: " + (lc.message || "unknown error");
      if (ko.status == "ok") text += ", offered to the keyholder";
      if (ko.status == "error") text += ". Keyholder offer: " + (ko.message || "failed");
      showResult(id, text);
    }).catch(() => {});
  }, 2000);
}

function countDown() {
  if (0 == values.seconds && 0 == values.minutes && 0 == values.hours) {
    clearInterval(values.interval);
    values.interval = null;
    values.init = values.active = 1;
    values.lock = !1;
    return;
  }
  if (0 < values.seconds) {
    --values.seconds;
  } else {
    values.seconds = 59;
    if (0 < values.minutes) {
      --values.minutes;
    } else {
      values.minutes = 59;
      if (0 < values.hours)
        --values.hours;
    }
  }
  refreshTimer();
}

function getState() {
  //console.log();
  let ajaxRequest = new XMLHttpRequest;
  let status = 0;
  ajaxRequest.open("GET", "getState", !0);
  ajaxRequest.timeout = 3500;
  ajaxRequest.ontimeout = function(e) {
    document.getElementById("status").innerHTML = "Not connected";
    status = 0;
  };
  ajaxRequest.onreadystatechange = function() {
    if (4 == ajaxRequest.readyState && (200 == ajaxRequest.status)) {
      status = 1;
      values.lidstate = Number(ajaxRequest.responseText.split(";")[0]);
      values.lockstate = Number(ajaxRequest.responseText.split(";")[1]);
      values.lockstatetext = ajaxRequest.responseText.split(";")[2];
      values.keyinbox = Number(ajaxRequest.responseText.split(";")[4]);
      values.chasterActive = Number(ajaxRequest.responseText.split(";")[6]);
      if (values.chasterActive == 0) {
      switch (values.lockstate) {
      case 0:
        document.getElementById("Helptext").innerHTML = "Box is free to open anytime.";
        break;
      case 1:
        document.getElementById("Helptext").innerHTML = "Box is free to open only once and will be locked when closed again.";
        break;
      case 2:
        if (values.lidstate == 0) {
          document.getElementById("Helptext").innerHTML = "Box is locked indefinitely.";
        } else {
          document.getElementById("Helptext").innerHTML = "Box will be locked indefinitely when lid is closed.";
        }
        break;
      case 3:
        if (values.lidstate == 0) {
          document.getElementById("Helptext").innerHTML = "Box is locked until end of timer. It will then be free to open until manually locked.";
        } else {
          document.getElementById("Helptext").innerHTML = "Box will be locked until end of timer when lid is closed.";
        }
        break;
      case 4:
        if (values.lidstate == 0) {
          document.getElementById("Helptext").innerHTML = "Box is locked until end of timer. It will then be free to open only once and then locked back.";
        } else {
          document.getElementById("Helptext").innerHTML = "Box will be locked until end of timer when lid is closed.";
        }
        break;

      }
      } else {
        document.getElementById("Helptext").innerHTML = "Box is tied to a Chaster.app lock.";
      }
      if (ajaxRequest.responseText.split(";")[3] == '' && values.settingTimer == 0) {
        values.hours = values.minutes = values.seconds  = 0;
        refreshTimer();
      }
      console.log(values.lidstate, values.lockstate, values.lockstatetext);
      if (values.lidstate == 0) {
        document.getElementById("lidstate").innerHTML = "Closed";
        document.getElementById("lidstate").className = "status";
        if (values.lockstate < 2) {
          document.getElementById("HelptextLid").innerHTML = "Box Lid is closed and can be opened by slave.";
        } else {
          document.getElementById("HelptextLid").innerHTML = "Box Lid is closed and cannot be opened by slave.";
        }
      } else {
        document.getElementById("lidstate").innerHTML = "Open";
        if (values.lockstate < 2) {
          document.getElementById("lidstate").className = "status";
          document.getElementById("HelptextLid").innerHTML = "Box Lid is open.";
        } else {
          document.getElementById("lidstate").className = "status warn";
          document.getElementById("HelptextLid").innerHTML = "Box Lid is open and slave is asked to close it.";
        }
      }
      var keyInBoxEl = document.getElementById("keyinbox");  // not on every page
      if (!keyInBoxEl) {
        // nothing to show
      } else if (values.keyinbox == 0) {
        document.getElementById("keyinbox").innerHTML = "Not In The Box";
        if (values.lockstate < 2) {
          document.getElementById("keyinbox").className = "status";
        } else {
          document.getElementById("keyinbox").className = "status warn";
        }
      } else {
        document.getElementById("keyinbox").innerHTML = "In The Box";
        document.getElementById("keyinbox").className = "status ok";
      }
      if (values.chasterActive == 1) {
        document.getElementById("status").innerHTML = values.lockstatetext;
        document.getElementById("chasterCtrl").style.display = "none";
      } else {
        document.getElementById("status").className = "status locked";
        document.getElementById("status").innerHTML = values.lockstatetext;
        document.getElementById("chasterCtrl").style.display = "block";
        loadSelfLockForm();
        if (values.lockstate > 2) {
          let t = Number(ajaxRequest.responseText.split(";")[3]);
          values.hours = Math.floor(t / 36e5);
          values.minutes = Math.floor(t%36e5/6e4);
          values.seconds = Math.floor(t%6e4/1e3);
          if (!values.interval) values.interval = setInterval(() => {countDown();}, 1e3);
          console.log('refreshTimer', values.hours, values.minutes, values.seconds);
        } else {

          if (values.interval) clearInterval(values.interval);
        }
      }


    } else {
      if (0 == status) {
        document.getElementById("status").innerHTML = "Lock Status: not connected";
        document.getElementById("status").className = "status";
      }
      if (document.getElementById("keyinbox")) document.getElementById("keyinbox").innerHTML = "";
      document.getElementById("lidstate").innerHTML = "";
      document.getElementById("HelptextLid").innerHTML = "";
      document.getElementById("Helptext").innerHTML = "";

      document.getElementById("chasterCtrl").style.display = "none";
      status = 0;
    }
  };
  try {
    ajaxRequest.send();
  } catch (e) {
    if (0 == status) {
      document.getElementById("status").innerHTML = "Not connected";
    }
    if (document.getElementById("keyinbox")) document.getElementById("keyinbox").innerHTML = "";
    document.getElementById("lidstate").innerHTML = "";
    document.getElementById("HelptextLid").innerHTML = "";
    document.getElementById("Helptext").innerHTML = "";

    document.getElementById("chasterCtrl").style.display = "none";

    status = 0;
  }
}

function runLoad() {
  getState();
  if (!values.intervalAlive) values.intervalAlive = setInterval(() => {getState();}, 4e3);
}
