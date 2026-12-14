// Documentation search. Loads the index Jekyll generated for this page's
// language (search.json or ja/search.json) and matches by substring, so
// Japanese works without word splitting. A section is [anchor, heading, text,
// bold terms]; explicit anchors (sort-particles) count like words of the
// heading. When no entry contains every term,
// entries that share most of the query's character pairs (bigrams) are shown.
(function () {
  "use strict";
  var form = document.getElementById("site-search");
  if (!form) return;
  var input = form.querySelector("input");
  var panel = document.getElementById("site-search-results");
  var status = document.getElementById("site-search-status");
  var entries = null;
  var loading = null;
  var active = -1;
  var MAX_RESULTS = 20;
  var CONTEXT = 60;

  form.hidden = false;

  // Case, width (NFKC) and quote folding, one character at a time so that
  // offsets in the folded text are offsets in the shown text.
  function normalize(text) {
    return (text || "").replace(/[\s\S]/g, function (c) {
      if (/\s/.test(c)) return " ";
      if (c === "‘" || c === "’") return "'";
      if (c === "“" || c === "”") return '"';
      var folded = c.normalize("NFKC").toLowerCase();
      if (folded.length === 1) return folded;
      return c.toLowerCase().length === 1 ? c.toLowerCase() : c;
    });
  }

  function decode(text) {
    if (text.indexOf("&") < 0) return text;
    var area = document.createElement("textarea");
    area.innerHTML = text;
    return area.value;
  }

  function load() {
    if (!loading) {
      loading = fetch(form.getAttribute("data-index"))
        .then(function (response) {
          if (!response.ok) throw new Error(response.status);
          return response.json();
        })
        .then(function (pages) {
          entries = [];
          pages.forEach(function (page) {
            var title = decode(page.t || "");
            page.s.forEach(function (section) {
              var heading = decode(section[1]);
              var text = decode(section[2]);
              var terms = decode(section[3] || "");
              entries.push({
                url: page.u + (section[0] ? "#" + encodeURIComponent(section[0]) : ""),
                title: title, heading: heading, text: text, terms: terms,
                keyTitle: normalize(title), keyHeading: normalize(heading), keyText: normalize(text),
                keyTerms: normalize(terms), keyAnchor: normalize(section[0].replace(/-/g, " "))
              });
            });
          });
        });
      loading.catch(function () { loading = null; });
    }
    return loading;
  }

  function bigrams(text) {
    var pairs = [];
    var compact = text.replace(/ /g, "");
    for (var i = 0; i + 1 < compact.length; i++) pairs.push(compact.substr(i, 2));
    return pairs;
  }

  function search(query) {
    var terms = normalize(query).trim().split(" ").filter(Boolean);
    if (!terms.length) return [];
    var results = [];
    entries.forEach(function (entry) {
      var score = 0;
      for (var i = 0; i < terms.length; i++) {
        var term = terms[i];
        var inHeading = entry.keyHeading.indexOf(term);
        var inTitle = entry.keyTitle.indexOf(term);
        var inText = entry.keyText.indexOf(term);
        var inTerms = entry.keyTerms.indexOf(term);
        var inAnchor = entry.keyAnchor.indexOf(term);
        if (inHeading < 0 && inTitle < 0 && inText < 0 && inTerms < 0 && inAnchor < 0) return;
        if (inHeading >= 0) score += inHeading === 0 ? 12 : 10;
        else if (inAnchor >= 0) score += 9;
        if (inTerms >= 0) score += 2;
        if (inTitle >= 0) score += 5;
        if (inText >= 0) score += 3 + Math.max(0, 2 - inText / 200);
      }
      results.push({ entry: entry, score: score, terms: terms });
    });
    if (!results.length) {
      // Near matches: most of the query's character pairs appear in the entry.
      var pairs = bigrams(terms.join(""));
      if (pairs.length >= 2) {
        entries.forEach(function (entry) {
          var key = entry.keyHeading + " " + entry.keyTitle + " " + entry.keyText + " " + entry.keyTerms;
          var found = pairs.filter(function (pair) { return key.indexOf(pair) >= 0; });
          var ratio = found.length / pairs.length;
          if (ratio >= 0.6) results.push({ entry: entry, score: ratio, terms: found });
        });
      }
    }
    results.sort(function (a, b) { return b.score - a.score; });
    return results.slice(0, MAX_RESULTS);
  }

  function escapeHtml(text) {
    return text.replace(/[&<>"]/g, function (c) {
      return { "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c];
    });
  }

  // Wraps the matched terms in <mark>.
  function highlight(text, terms) {
    var key = normalize(text);
    var marks = [];
    terms.forEach(function (term) {
      for (var at = key.indexOf(term); at >= 0 && term; at = key.indexOf(term, at + term.length)) {
        marks.push([at, at + term.length]);
      }
    });
    marks.sort(function (a, b) { return a[0] - b[0]; });
    var html = "";
    var position = 0;
    marks.forEach(function (mark) {
      if (mark[0] < position) return;
      html += escapeHtml(text.slice(position, mark[0])) + "<mark>" + escapeHtml(text.slice(mark[0], mark[1])) + "</mark>";
      position = mark[1];
    });
    return html + escapeHtml(text.slice(position));
  }

  function snippet(entry, terms) {
    var at = -1;
    var text = entry.text;
    var key = entry.keyText;
    for (var pass = 0; pass < 2 && at < 0; pass++) {
      if (pass === 1) { text = entry.terms; key = entry.keyTerms; }
      for (var i = 0; i < terms.length && at < 0; i++) at = key.indexOf(terms[i]);
    }
    if (at < 0) {
      text = entry.text;
      return text.length > CONTEXT * 2 ? text.slice(0, CONTEXT * 2) + "…" : text;
    }
    var start = Math.max(0, at - CONTEXT);
    var end = Math.min(text.length, at + CONTEXT * 2);
    return (start > 0 ? "…" : "") + text.slice(start, end) + (end < text.length ? "…" : "");
  }

  function close() {
    panel.hidden = true;
    panel.innerHTML = "";
    input.setAttribute("aria-expanded", "false");
    input.removeAttribute("aria-activedescendant");
    active = -1;
  }

  function render(results) {
    active = -1;
    input.removeAttribute("aria-activedescendant");
    if (!input.value.trim()) {
      close();
      status.textContent = "";
      return;
    }
    if (results.length) {
      panel.innerHTML = results.map(function (result, index) {
        var entry = result.entry;
        var where = entry.heading && entry.heading !== entry.title
          ? escapeHtml(entry.title) + " › " + highlight(entry.heading, result.terms)
          : highlight(entry.title, result.terms);
        return '<li role="option" id="site-search-result-' + index + '"><a href="' + escapeHtml(entry.url) + '" tabindex="-1">' +
          '<span class="search-result-title">' + where + "</span>" +
          '<span class="search-result-text">' + highlight(snippet(entry, result.terms), result.terms) + "</span></a></li>";
      }).join("");
      status.textContent = form.getAttribute("data-count").replace("{0}", results.length);
    } else {
      panel.innerHTML = '<li class="search-result-empty">' + escapeHtml(form.getAttribute("data-empty")) + "</li>";
      status.textContent = form.getAttribute("data-empty");
    }
    panel.hidden = false;
    input.setAttribute("aria-expanded", "true");
  }

  function update() {
    load().then(function () { render(search(input.value)); }, function () {
      panel.innerHTML = '<li class="search-result-empty">' + escapeHtml(form.getAttribute("data-failed")) + "</li>";
      panel.hidden = false;
      status.textContent = form.getAttribute("data-failed");
    });
  }

  function move(step) {
    var items = panel.querySelectorAll("li[role=option]");
    if (!items.length) return;
    if (active >= 0) items[active].classList.remove("active");
    active = (active + step + items.length) % items.length;
    items[active].classList.add("active");
    items[active].scrollIntoView({ block: "nearest" });
    input.setAttribute("aria-activedescendant", items[active].id);
  }

  input.addEventListener("focus", function () {
    load().catch(function () {});
    if (input.value.trim()) update();
  });
  input.addEventListener("input", update);
  input.addEventListener("keydown", function (event) {
    if (event.key === "ArrowDown") { move(1); event.preventDefault(); }
    else if (event.key === "ArrowUp") { move(-1); event.preventDefault(); }
    else if (event.key === "Escape") { input.value = ""; close(); status.textContent = ""; }
  });
  form.addEventListener("submit", function (event) {
    event.preventDefault();
    var items = panel.querySelectorAll("li[role=option] a");
    var target = items[Math.max(active, 0)];
    if (target) window.location.href = target.href;
  });
  document.addEventListener("keydown", function (event) {
    var tag = (event.target.tagName || "").toLowerCase();
    if (event.key !== "/" || event.ctrlKey || event.metaKey || event.altKey || event.target.isContentEditable ||
        tag === "input" || tag === "textarea" || tag === "select") return;
    event.preventDefault();
    input.focus();
    input.select();
  });
  panel.addEventListener("click", function (event) {
    if (event.target.closest("a")) setTimeout(close, 0);
  });
  document.addEventListener("click", function (event) {
    if (!form.contains(event.target)) close();
  });
})();
