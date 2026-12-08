"use strict";

// Runs before the page is drawn, so a visitor who chose light sees no dark flash.
try {
  if (window.localStorage.getItem("dalinira-theme") === "light") {
    document.documentElement.setAttribute("data-theme", "light");
  }
} catch (error) {
  // Storage can be blocked; the default dark theme stays.
}
