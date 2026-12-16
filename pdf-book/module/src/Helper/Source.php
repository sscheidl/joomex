<?php
namespace Joomex\Module\Pdfbook\Site\Helper;

defined('_JEXEC') or die;

/** Resolves public PDFs inside Joomla's images directory or one configured further directory; never fetches a remote URL. */
final class Source
{
    /** Top-level directories of a Joomla installation that never hold public documents. Same list as in media/js/model.js. */
    private const SYSTEM_DIRECTORIES = ['administrator', 'api', 'bin', 'cache', 'cli', 'components', 'includes', 'installation',
        'language', 'layouts', 'libraries', 'logs', 'media', 'modules', 'plugins', 'templates', 'tmp'];

    /**
     * Normalizes the "further PDF directory" setting: "" if empty, otherwise "name" or "name/sub" without outer slashes.
     * Only ASCII letters, digits, "-" and "_" are allowed, so no encoding, dot or drive syntax can occur. The rule and
     * the shared vectors in tests/directory-vectors.json are the same as for mediaRoot() in media/js/model.js.
     */
    public static function directory(string $input): string
    {
        $input = trim($input, " \t\n\r");
        if ($input === '') {
            return '';
        }
        if (strlen($input) > 255 || preg_match('~^/?([A-Za-z0-9_][A-Za-z0-9_-]*(?:/[A-Za-z0-9_][A-Za-z0-9_-]*)*)/?$~D', $input, $match) !== 1
            || in_array(strtolower(explode('/', $match[1])[0]), self::SYSTEM_DIRECTORIES, true)) {
            throw new \InvalidArgumentException('Das weitere PDF-Verzeichnis ist ungültig oder ein gesperrtes Systemverzeichnis.');
        }
        return $match[1];
    }

    /** Path of a PDF given relative to the further directory; a path that already starts with the directory is kept. */
    public static function inDirectory(string $file, string $directory): string
    {
        $file = ltrim(trim($file), '/');
        return str_starts_with($file, $directory . '/') ? $file : $directory . '/' . $file;
    }

    /**
     * Accepts "images/…pdf", optionally with one leading "/" (legacy root-relative paths) and
     * optionally with the Joomla media-field suffix "#joomlaImage://…". Spaces are allowed and
     * returned URL-encoded; every other control character, "\", ":", "?", "#" and "%" after decoding is rejected.
     * $directory is a value returned by directory(): PDFs below it are accepted in the same way as those below images.
     */
    public static function resolve(string $input, string $sitePath, string $directory = ''): string
    {
        $input = self::normalize($input, $directory);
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
        $base = self::baseOf($decoded, $directory);
        if ($base === '') {
            throw new \InvalidArgumentException($directory === '' ? 'PDF muss im Medienverzeichnis images liegen.'
                : 'PDF muss im Medienverzeichnis images oder im weiteren PDF-Verzeichnis liegen.');
        }
        $root = realpath($sitePath . '/' . $base);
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

    /** The allowed directory that contains the given path ("images" or the further directory), or "" if there is none. */
    public static function baseOf(string $path, string $directory = ''): string
    {
        if ($directory !== '' && str_starts_with($path, $directory . '/')) {
            return $directory;
        }
        return str_starts_with($path, 'images/') ? 'images' : '';
    }

    private static function normalize(string $input, string $directory): string
    {
        $input = trim($input);
        $suffix = strpos($input, '#joomlaImage://');
        if ($suffix !== false) {
            $input = substr($input, 0, $suffix);
        }
        if (str_starts_with($input, '/images/') || ($directory !== '' && str_starts_with($input, '/' . $directory . '/'))) {
            $input = substr($input, 1);
        }
        return $input;
    }
}
