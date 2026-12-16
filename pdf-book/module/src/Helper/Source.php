<?php
namespace Joomex\Module\Pdfbook\Site\Helper;

defined('_JEXEC') or die;

/** Resolves public PDFs inside a public top-level directory of the Joomla installation, such as images; never fetches a remote URL. */
final class Source
{
    /** Top-level directories of a Joomla installation that never hold public documents. Same list as in media/js/model.js. */
    private const SYSTEM_DIRECTORIES = ['administrator', 'api', 'bin', 'cache', 'cli', 'components', 'includes', 'installation',
        'language', 'layouts', 'libraries', 'logs', 'media', 'modules', 'plugins', 'templates', 'tmp'];

    /**
     * Whether a top-level directory may hold public PDFs. Only ASCII letters, digits, "-" and "_" are allowed, so no
     * encoding, dot or drive syntax can occur. Same rule as publicDirectory() in media/js/model.js, checked against the
     * shared vectors in tests/directory-vectors.json.
     */
    public static function isPublicDirectory(string $name): bool
    {
        return strlen($name) <= 255 && preg_match('/^[A-Za-z0-9_][A-Za-z0-9_-]*$/D', $name) === 1
            && !in_array(strtolower($name), self::SYSTEM_DIRECTORIES, true);
    }

    /**
     * Accepts "images/…pdf" or a path in another public top-level directory, optionally with one leading "/" (legacy
     * root-relative paths) and optionally with the Joomla media-field suffix "#joomlaImage://…". Spaces are allowed and
     * returned URL-encoded; every other control character, "\", ":", "?", "#" and "%" after decoding is rejected.
     */
    public static function resolve(string $input, string $sitePath): string
    {
        $input = self::normalize($input);
        if ($input === '' || strlen($input) > 2048 || preg_match('/[\\x00-\\x1f\\x7f\\\\:?#]/', $input)) {
            throw new \InvalidArgumentException('Ungültiger PDF-Pfad.');
        }
        $decoded = rawurldecode($input);
        if (preg_match('/[%\\x00-\\x1f\\x7f\\\\:?#]/', $decoded)
            || preg_match('~(?:^|/)\.{1,2}(?:/|$)~', $decoded)
            || preg_match('~(?:^|/) | (?:/|$)|\.(?:/|$)~', $decoded)
            || !preg_match('/\.pdf$/i', $decoded)) {
            throw new \InvalidArgumentException('Ungültiger PDF-Pfad.');
        }
        [$directory, $rest] = explode('/', $decoded, 2) + [1 => ''];
        if ($rest === '' || !self::isPublicDirectory($directory)) {
            throw new \InvalidArgumentException('PDF muss in einem öffentlichen Verzeichnis liegen, z. B. images/heft.pdf. Systemverzeichnisse sind gesperrt.');
        }
        $root = realpath($sitePath . '/' . $directory);
        $file = realpath($sitePath . '/' . $decoded);
        if ($root === false || $file === false || !is_file($file) || !is_readable($file)
            || !str_starts_with($file, $root . DIRECTORY_SEPARATOR)) {
            throw new \InvalidArgumentException('PDF ist nicht verfügbar oder liegt außerhalb des erlaubten Verzeichnisses.');
        }
        $size = filesize($file);
        if ($size === false || $size > 32 * 1024 * 1024) {
            throw new \InvalidArgumentException('PDF darf höchstens 32 MB groß sein.');
        }
        $handle = fopen($file, 'rb');
        if ($handle === false) {
            throw new \InvalidArgumentException('PDF ist nicht lesbar.');
        }
        try {
            $header = fread($handle, 1024);
        } finally {
            fclose($handle);
        }
        if ($header === false || !str_contains($header, '%PDF-')) {
            throw new \InvalidArgumentException('Die Datei ist kein PDF.');
        }
        return implode('/', array_map('rawurlencode', explode('/', $decoded)));
    }

    private static function normalize(string $input): string
    {
        $input = trim($input);
        $suffix = strpos($input, '#joomlaImage://');
        if ($suffix !== false) {
            $input = substr($input, 0, $suffix);
        }
        if (str_starts_with($input, '/') && !str_starts_with($input, '//')) {
            $input = substr($input, 1);
        }
        return $input;
    }
}
