// The address patterns that Moodle's documented web server configuration refuses ("deny all", nginx and Apache
// examples in Moodle's documentation: docs.moodle.org/en/Nginx, "Hiding internal files", and docs.moodle.org/en/Apache;
// the nginx example also refuses every path with a part that starts with a dot). Such rules apply to every address, also to the files of a SCORM package
// served through pluginfile.php: a package file whose path matches does not load in Moodle or Mebis (seen in Mebis on
// 2026-12-10 with vendor/fflate/browser.js). Used by tools/verify-package.mjs and the browser test harness.
export const MOODLE_DENIED = /\/vendor\/|\/node_modules\/|composer\.json|\/readme|\/README|readme\.txt|\/upgrade\.txt|\/UPGRADING\.md|db\/install\.xml|\/fixtures\/|\/behat\/|phpunit\.xml|\.lock|environment\.xml|\/install\.xml|\/moodle_readme|UPGRADING-CURRENT\.md|\/\./;
