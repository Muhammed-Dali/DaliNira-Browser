/**
 * DaliNira Browser Official Website - Vanilla JavaScript
 * Minimal, Security-First, Zero Dependencies, Zero Tracking
 */
"use strict";

document.addEventListener("DOMContentLoaded", function () {
  // Mobile Navigation Toggle
  var navToggle = document.querySelector(".mobile-nav-toggle");
  var siteNav = document.querySelector(".site-nav");

  if (navToggle && siteNav) {
    function setMenuOpen(isOpen) {
      navToggle.setAttribute("aria-expanded", String(isOpen));
      siteNav.classList.toggle("open", isOpen);
    }

    navToggle.addEventListener("click", function () {
      setMenuOpen(!siteNav.classList.contains("open"));
    });

    siteNav.querySelectorAll('a[href^="#"]').forEach(function (link) {
      link.addEventListener("click", function () {
        setMenuOpen(false);
      });
    });

    navToggle.closest(".site-header").addEventListener("keydown", function (event) {
      if (event.key === "Escape" && siteNav.classList.contains("open")) {
        setMenuOpen(false);
        navToggle.focus();
      }
    });
  }

  // Theme switch. Only the chosen theme name is kept, in this browser.
  var themeToggle = document.querySelector(".theme-toggle");
  if (themeToggle) {
    var root = document.documentElement;
    themeToggle.setAttribute("aria-pressed", String(root.getAttribute("data-theme") === "light"));
    themeToggle.addEventListener("click", function () {
      var light = root.getAttribute("data-theme") !== "light";
      if (light) root.setAttribute("data-theme", "light");
      else root.removeAttribute("data-theme");
      themeToggle.setAttribute("aria-pressed", String(light));
      try {
        window.localStorage.setItem("dalinira-theme", light ? "light" : "dark");
      } catch (error) {
        // Storage can be blocked; the choice then lasts for this page only.
      }
    });
  }

  // Copy Code Button Handlers
  var copyButtons = document.querySelectorAll(".copy-btn");
  copyButtons.forEach(function (btn) {
    btn.addEventListener("click", function () {
      var targetId = btn.getAttribute("data-target");
      if (!targetId) return;

      var targetEl = document.getElementById(targetId);
      if (!targetEl) return;

      var textToCopy = targetEl.textContent ? targetEl.textContent.trim() : "";
      if (!textToCopy) return;

      var originalText = btn.textContent;

      if (navigator.clipboard && navigator.clipboard.writeText) {
        navigator.clipboard.writeText(textToCopy).then(
          function () {
            btn.textContent = btn.getAttribute("data-copied") || "Copied!";
            btn.classList.add("copied");
            setTimeout(function () {
              btn.textContent = originalText;
              btn.classList.remove("copied");
            }, 2000);
          },
          function () {
            // Fallback: silent failure, no crash
          }
        );
      }
    });
  });

  // Back to Top Button
  var backToTopBtn = document.querySelector(".back-to-top");
  if (backToTopBtn) {
    backToTopBtn.addEventListener("click", function () {
      window.scrollTo({ top: 0, behavior: "smooth" });
    });
  }
});
