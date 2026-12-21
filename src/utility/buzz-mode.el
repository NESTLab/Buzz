;;; buzz-mode.el --- Major mode for Buzz scripts and robot descriptions -*- lexical-binding: t -*-

;; Copyright (c) 2015-2026 Carlo Pinciroli

;; Author: Carlo Pinciroli
;; Version: 2.0
;; Package-Requires: ((emacs "27.1"))
;; Keywords: languages
;; URL: https://github.com/MISTLab/Buzz
;; SPDX-License-Identifier: MIT

;; This file is not part of GNU Emacs.

;;; Commentary:

;; A major mode for Buzz, the programming language for robot swarms.  It
;; handles scripts (.bzz) and robot descriptions (.bzi), and gives:
;;
;; - highlighting and indentation;
;; - errors and warnings as you type, from the compiler bzzc: turn on
;;   `flymake-mode';
;; - C-c C-c to compile the script; M-g n goes to the next message;
;; - completion (C-M-i) and help in the echo area (Eldoc) for the names of
;;   the VM and those of the robot;
;; - the functions of the script in M-x imenu, and in the mode line with
;;   `which-function-mode'.
;;
;; Buzz installs this file in PREFIX/share/buzz/emacs.  To use it, add to
;; your init file:
;;
;;   (add-to-list 'load-path "/usr/local/share/buzz/emacs")
;;   (require 'buzz-mode)
;;   (add-hook 'buzz-mode-hook #'flymake-mode)
;;
;; or install it with M-x package-install-file.
;;
;; The robot: `buzz-robots' lists the robot descriptions to check a script
;; against, as `bzzc --robot' does.  Set it for a project in .dir-locals.el:
;;
;;   ((buzz-mode . ((buzz-robots . ("footbot")))))

;;; Code:

(require 'cl-lib)
(require 'flymake)

;;
;; Customization
;;

(defgroup buzz nil
  "Major mode for Buzz scripts and robot descriptions."
  :tag "Buzz"
  :group 'languages)

(defcustom buzz-indent-level 2
  "Number of spaces for each indentation step in `buzz-mode'."
  :type 'integer
  :safe 'integerp)

(defcustom buzz-bzzc-program "bzzc"
  "The Buzz compiler, for Flymake, \\[buzz-compile], and the built-in names."
  :type 'string)

(defun buzz--string-list-p (x)
  "Return non-nil if X is a list of strings."
  (and (listp x) (cl-every #'stringp x)))

(defcustom buzz-robots nil
  "Robot descriptions to check scripts against, as for `bzzc --robot'.
Each is a .bzi file, or the name of an installed description, such as
\"footbot\".  With several, the script must work on all the robots."
  :type '(repeat string)
  :safe #'buzz--string-list-p)

(defcustom buzz-include-path nil
  "Directories where bzzc also looks for included files, as for `bzzc -I'.
Relative directories are relative to the directory of the script."
  :type '(repeat directory)
  :safe #'buzz--string-list-p)

(defcustom buzz-robot-directory nil
  "Directory of the installed robot descriptions.
When nil, it is found from the location of bzzc or of this file.  Set it
when bzzc looks for them somewhere else than where they are."
  :type '(choice (const :tag "Find it" nil) directory))

(defcustom buzz-electric-pair t
  "Non-nil means typing an opening bracket or quote also inserts the closing one."
  :type 'boolean)

;;
;; Syntax
;;

(defvar buzz-mode-syntax-table
  (let ((table (make-syntax-table)))
    ;; Comments go from # to the end of the line
    (modify-syntax-entry ?# "<" table)
    (modify-syntax-entry ?\n ">" table)
    ;; Strings use either quote
    (modify-syntax-entry ?\" "\"" table)
    (modify-syntax-entry ?' "\"" table)
    (modify-syntax-entry ?\\ "\\" table)
    ;; Operators
    (dolist (c '(?+ ?- ?* ?/ ?^ ?% ?> ?< ?= ?? ?: ?! ?& ?| ?.))
      (modify-syntax-entry c "." table))
    (modify-syntax-entry ?_ "w" table)
    table)
  "Syntax table of `buzz-mode'.")

;;
;; Highlighting
;;

(defconst buzz--name-regexp "[[:alpha:]_][[:alnum:]_]*"
  "A Buzz name.")

(defconst buzz--dotted-regexp
  (concat buzz--name-regexp "\\(?:\\." buzz--name-regexp "\\)*")
  "A Buzz name, possibly in tables, such as math.rng.uniform.")

(defconst buzz--keywords
  '("var" "nil" "if" "else" "function" "return" "for" "while" "break" "continue"
    "and" "or" "not" "size" "foreach" "map" "reduce" "include" "import" "strict")
  "Words shown as keywords.")

(defconst buzz--builtins
  '("swarm" "stigmergy" "neighbors" "self" "id" "math" "io" "string")
  "Names shown as built in.")

(defconst buzz--number-regexp
  "\\_<\\(?:0[xX][[:xdigit:]]+\\|[[:digit:]]+\\(?:\\.[[:digit:]]*\\)?\\(?:[eE][-+]?[[:digit:]]+\\)?\\)\\_>"
  "Numbers: 42, 0xFF, 4.2, 4., 1e-3.")

(defvar buzz-font-lock-keywords
  `((,(regexp-opt '("true" "false") 'symbols) . font-lock-constant-face)
    (,buzz--number-regexp . font-lock-constant-face)
    (,(regexp-opt buzz--builtins 'symbols) . font-lock-builtin-face)
    (,(regexp-opt buzz--keywords 'symbols) . font-lock-keyword-face)
    (,(concat "\\(" buzz--name-regexp "\\)\\s-*(") 1 font-lock-function-name-face)
    ("\\_<[[:upper:]][[:upper:][:digit:]_]*\\_>" . font-lock-constant-face)
    (,(concat "\\_<" buzz--name-regexp "\\_>") . font-lock-variable-name-face))
  "Highlighting in `buzz-mode'.")

;;
;; Indentation
;;

(defconst buzz--continuing-start-regexp
  "[ \t]*\\(?:[-+*/%^=<>&|?:]\\|\\(?:and\\|or\\)\\_>\\)"
  "A line that starts like this continues the expression of the line before.")

(defun buzz--code-end (pos)
  "Return the end of the code before POS, skipping whitespace and comments."
  (save-excursion
    (goto-char pos)
    (forward-comment (- (point)))
    (point)))

(defun buzz--ends-with-operator-p (pos)
  "Return non-nil if the code that ends at POS ends with a binary operator."
  (save-excursion
    (goto-char pos)
    (or (memq (char-before) '(?+ ?- ?* ?/ ?% ?^ ?= ?< ?> ?& ?| ?? ?:))
        (looking-back "\\_<\\(?:and\\|or\\|not\\)" (max (point-min) (- pos 3))))))

(defun buzz--continues-p (bol depth)
  "Return non-nil if the line at BOL continues the expression of the line before.
DEPTH is the bracket depth at BOL."
  (save-excursion
    (goto-char bol)
    (or (looking-at-p buzz--continuing-start-regexp)
        (let ((prev (buzz--code-end bol)))
          (and (> prev (point-min))
               (= (car (syntax-ppss prev)) depth)
               (buzz--ends-with-operator-p prev))))))

(defun buzz--anchor (pos depth)
  "Return the start of the line of POS, or of the line that opened its brackets.
The line returned starts at a bracket depth no larger than DEPTH."
  (save-excursion
    (goto-char pos)
    (beginning-of-line)
    (let ((ppss (syntax-ppss)))
      (when (> (car ppss) depth)
        (goto-char (nth depth (nth 9 ppss)))
        (beginning-of-line)))
    (point)))

(defun buzz--header-indentation (prev opening)
  "Return the indentation for the body of a header that ends at PREV.
A header is `if(...)', `while(...)', `for(...)' or `else', and also
`function f(...)' when OPENING is non-nil, as the body then starts with
`{'.  Return nil if the code that ends at PREV is not a header."
  (save-excursion
    (goto-char prev)
    (cond
     ((looking-back "\\_<else" (max (point-min) (- prev 4)))
      (current-indentation))
     ((eq (char-before) ?\))
      (condition-case nil
          (progn
            (backward-sexp)
            (skip-chars-backward " \t")
            (when (looking-back
                   (if opening
                       (concat "\\_<\\(?:if\\|while\\|for\\|function\\(?:[ \t]+"
                               buzz--dotted-regexp "\\)?\\)")
                     "\\_<\\(?:if\\|while\\|for\\)")
                   (line-beginning-position))
              (current-indentation)))
        (scan-error nil))))))

(defun buzz--calculate-indentation ()
  "Return the column for the current line, or nil to leave it as it is."
  (save-excursion
    (beginning-of-line)
    (let* ((bol (point))
           (ppss (syntax-ppss))
           (depth (car ppss))
           (open (nth 1 ppss)))
      (unless (nth 3 ppss)
        (back-to-indentation)
        (let ((closing (looking-at-p "[]})]"))
              (opening (looking-at-p "{"))
              (prev (buzz--code-end bol)))
          (cond
           ;; A closing bracket goes under the line that opened it
           ((and open closing)
            (goto-char open)
            (current-indentation))
           ;; Inside ( or [, after a line that ends with a comma or an
           ;; operator, and with something after the bracket: align with it
           ((and open
                 (memq (char-after open) '(?\( ?\[))
                 (save-excursion
                   (goto-char open)
                   (let ((end (buzz--code-end (line-end-position))))
                     (or (eq (char-before end) ?,)
                         (buzz--ends-with-operator-p end))))
                 (progn (goto-char (1+ open))
                        (skip-chars-forward " \t")
                        (not (looking-at-p "#\\|$"))))
            (current-column))
           (t
            (let ((header (and (> prev (or open (point-min)))
                               (buzz--header-indentation prev opening))))
              (cond
               ;; The body of if, while, for, function or else
               (header
                (if opening header (+ header buzz-indent-level)))
               ;; A line that continues the expression of the line before
               ((and (> prev (or open (point-min)))
                     (buzz--continues-p bol depth))
                (let ((anchor (buzz--anchor prev depth)))
                  (goto-char anchor)
                  (+ (current-indentation)
                     (if (buzz--continues-p anchor depth) 0 buzz-indent-level))))
               ;; One step more than the line that opened the bracket
               (open
                (goto-char open)
                (+ (current-indentation) buzz-indent-level))
               (t 0))))))))))

(defun buzz-indent-line ()
  "Indent the current line as Buzz code.
The cursor stays where it is, unless it is in the indentation."
  (interactive)
  (let ((column (buzz--calculate-indentation)))
    (cond
     ((null column) 'noindent)
     ((<= (current-column) (current-indentation))
      (indent-line-to column))
     (t
      (save-excursion (indent-line-to column))))))

;;
;; Functions in the script, for Imenu and `which-function-mode'
;;

(defvar buzz-imenu-generic-expression
  `((nil ,(concat "^[ \t]*function[ \t]+\\(" buzz--dotted-regexp "\\)[ \t]*(") 1)
    (nil ,(concat "^[ \t]*\\(?:var[ \t]+\\)?\\(" buzz--dotted-regexp
                  "\\)[ \t]*=[ \t]*function[ \t]*(")
         1)
    ("Variables" ,(concat "^var[ \t]+\\(" buzz--dotted-regexp "\\)") 1))
  "What Imenu lists in a Buzz buffer: functions, and variables of the top level.")

;;
;; The compiler
;;

(defun buzz--include-arguments ()
  "Return the bzzc arguments for the robots and the include path.
When `buzz-robot-directory' is set, the robots are given with their files,
as bzzc would not look there."
  (append (cl-mapcan (lambda (r)
                       (list "--robot"
                             (or (and buzz-robot-directory (buzz--find-description r))
                                 r)))
                     buzz-robots)
          (and buzz-include-path
               (list "-I" (mapconcat #'identity buzz-include-path ":")))))

(defun buzz--script-p ()
  "Return non-nil if the buffer is a script, nil if it is a robot description."
  (not (and buffer-file-name (string-match-p "\\.bzi\\'" buffer-file-name))))

(defun buzz-compile (&optional edit)
  "Compile the script of the current buffer with bzzc.
The command uses `buzz-robots' and `buzz-include-path'.  With a prefix
argument EDIT, you can change the command first."
  (interactive "P")
  (unless buffer-file-name
    (user-error "The buffer has no file to compile"))
  (let* ((file (file-name-nondirectory buffer-file-name))
         (args (if (buzz--script-p)
                   (append (buzz--include-arguments) (list file))
                 ;; A robot description: check it with an empty script
                 (append (buzz--include-arguments)
                         (list "--robot" file "--check" "/dev/null"))))
         (command (mapconcat #'shell-quote-argument
                             (cons buzz-bzzc-program args) " ")))
    (compile (if edit (read-shell-command "Compile command: " command) command))))

;;
;; Flymake
;;

(defvar-local buzz--flymake-process nil
  "The bzzc process of the last Flymake check.")

(defconst buzz--message-regexp
  "^\\(.+?\\):\\(?:\\([0-9]+\\):\\([0-9]+\\):\\)? \\(error\\|warning\\|note\\): \\(.*\\)$"
  "A message of bzzc: file, line, column, severity and text.")

(defun buzz--diag-region (line col)
  "Return the region for a message at LINE and COL, a column in bytes."
  (save-excursion
    (save-restriction
      (widen)
      (goto-char (point-min))
      (forward-line (1- line))
      (let* ((bol (point))
             (pos (byte-to-position (+ (position-bytes bol) (max 0 (1- col))))))
        (flymake-diag-region (current-buffer) line
                             (1+ (- (min (or pos bol) (line-end-position)) bol)))))))

(defun buzz--include-region (file)
  "Return the region of the include statement for FILE, or of the first line."
  (save-excursion
    (save-restriction
      (widen)
      (goto-char (point-min))
      (let ((name (file-name-nondirectory file))
            (region nil))
        (while (and (not region)
                    (re-search-forward "^[ \t]*include[ \t]+[\"']\\([^\"'\n]+\\)" nil t))
          (when (string= (file-name-nondirectory (match-string 1)) name)
            (setq region (cons (line-beginning-position) (line-end-position)))))
        (or region
            (flymake-diag-region (current-buffer) 1))))))

(defun buzz--flymake-parse (source copy output)
  "Return the Flymake diagnostics for SOURCE in the bzzc OUTPUT buffer.
COPY is the file that bzzc compiled instead of SOURCE."
  (let ((copy (file-truename copy))
        (diags nil))
    (with-current-buffer output
      (goto-char (point-min))
      (while (re-search-forward buzz--message-regexp nil t)
        (let* ((file (match-string 1))
               (line (and (match-string 2) (string-to-number (match-string 2))))
               (col (and (match-string 3) (string-to-number (match-string 3))))
               (type (pcase (match-string 4)
                       ("error" :error) ("warning" :warning) (_ :note)))
               (text (match-string 5))
               (tool (string= file "bzzc"))
               (here (and (not tool) (string= (file-truename file) copy))))
          (with-current-buffer source
            (let ((region (cond ((and here line) (buzz--diag-region line col))
                                ((or here tool) (flymake-diag-region source 1))
                                (t (buzz--include-region file)))))
              (unless (or here tool)
                (setq text (format "%s%s: %s" (file-name-nondirectory file)
                                   (if line (format ":%d" line) "") text)))
              (when region
                (push (flymake-make-diagnostic source (car region) (cdr region)
                                               type text)
                      diags)))))))
    (nreverse diags)))

(defun buzz-flymake (report-fn &rest _args)
  "Check the buffer with bzzc, and give the messages to REPORT-FN for Flymake."
  (unless (executable-find buzz-bzzc-program)
    (error "Can't find %s; set `buzz-bzzc-program'" buzz-bzzc-program))
  (when (process-live-p buzz--flymake-process)
    (kill-process buzz--flymake-process))
  (unless (file-remote-p default-directory)
    (let* ((source (current-buffer))
           (dir (make-temp-file "buzz-flymake-" t))
           (name (if buffer-file-name
                     (file-name-nondirectory buffer-file-name)
                   "buffer.bzz"))
           (copy (expand-file-name name dir))
           (empty (expand-file-name "empty.bzz" dir))
           (script (buzz--script-p))
           (args (append (list "--check")
                         (buzz--include-arguments)
                         (if script
                             (list copy)
                           ;; A robot description: check it with an empty script
                           (list "--robot" copy empty)))))
      (let ((coding-system-for-write 'utf-8-unix))
        (save-restriction
          (widen)
          (write-region nil nil copy nil 'silent))
        (unless script
          (write-region "" nil empty nil 'silent)))
      (setq buzz--flymake-process
            (make-process
             :name "buzz-flymake"
             :noquery t
             :connection-type 'pipe
             :buffer (generate-new-buffer " *buzz-flymake*")
             :command (cons buzz-bzzc-program args)
             :sentinel
             (lambda (proc _event)
               (unless (process-live-p proc)
                 (unwind-protect
                     (when (and (buffer-live-p source)
                                (eq proc (buffer-local-value 'buzz--flymake-process
                                                             source)))
                       (funcall report-fn
                                (buzz--flymake-parse source copy (process-buffer proc))))
                   (kill-buffer (process-buffer proc))
                   (delete-directory dir t)))))))))

;;
;; The names a script can use: those of the VM, and those of the robot
;;

(defconst buzz--load-directory
  (file-name-directory (or load-file-name buffer-file-name default-directory))
  "The directory this file was loaded from.")

(defvar buzz--builtins-cache nil
  "The output of `bzzc --builtins', as (PROGRAM . TEXT).")

(defvar-local buzz--names-cache nil
  "The names a script can use, as (KEY . TABLE).")

(defun buzz--robot-directory ()
  "Return the directory of the installed robot descriptions, or nil."
  (or buzz-robot-directory
      (cl-find-if
       #'file-directory-p
       (delq nil
             (list (let ((bzzc (executable-find buzz-bzzc-program)))
                     (and bzzc (expand-file-name
                                "../share/buzz/robots"
                                (file-name-directory (file-truename bzzc)))))
                   (expand-file-name "../robots" buzz--load-directory))))))

(defun buzz--search-directories ()
  "Return the directories where bzzc looks for robot descriptions."
  (append (let ((env (getenv "BUZZ_INCLUDE_PATH")))
            (and env (split-string env ":" t)))
          buzz-include-path
          (let ((dir (buzz--robot-directory)))
            (and dir (list dir)))))

(defun buzz--find-description (name &optional dir)
  "Return the file of the robot description NAME, as bzzc finds it, or nil.
A relative NAME is first looked for in DIR, or in `default-directory'."
  (let ((given (expand-file-name name dir)))
    (cond ((file-regular-p given) given)
          ((file-name-absolute-p name) nil)
          (t (cl-some (lambda (d)
                        (let ((file (expand-file-name name d)))
                          (cond ((file-regular-p file) file)
                                ((file-regular-p (concat file ".bzi"))
                                 (concat file ".bzi")))))
                      (buzz--search-directories))))))

(defun buzz--add-name (table name kind params doc robot)
  "Add NAME to TABLE: KIND \"function\" or \"var\", PARAMS, DOC, and ROBOT.
ROBOT is nil for the names that every script gets."
  (let ((entry (gethash name table)))
    (if entry
        (progn
          (when robot
            (setcdr entry (plist-put (cdr entry) :robots
                                     (cl-adjoin robot (plist-get (cdr entry) :robots)
                                                :test #'equal))))
          (unless (plist-get (cdr entry) :doc)
            (setcdr entry (plist-put (cdr entry) :doc doc))))
      (puthash name
               (list kind :params params :doc doc
                     :robots (and robot (list robot)) :builtin (null robot))
               table))))

(defun buzz--parse-description (robot table dir seen)
  "Add the names of the robot description in the buffer to TABLE.
ROBOT is the name of the robot, nil for the built-in names.  DIR is the
directory of the description, for its includes.  SEEN is a list whose car
lists the files already read."
  (let ((decl (concat "[ \t]*\\(function\\|var\\)[ \t]+\\(" buzz--dotted-regexp
                      "\\)\\(?:[ \t]*(\\([^)]*\\))\\)?[ \t]*\\(?:#[ \t]*\\(.*\\)\\)?"))
        (doc nil))
    (goto-char (point-min))
    (while (not (eobp))
      (cond
       ((looking-at "[ \t]*#[ \t]?\\(.*\\)$")
        (push (match-string 1) doc))
       ((looking-at "[ \t]*include[ \t]+[\"']\\([^\"'\n]+\\)")
        (let ((file (and dir (buzz--find-description (match-string 1) dir))))
          (when (and file (not (member (file-truename file) (car seen))))
            (push (file-truename file) (car seen))
            (save-excursion
              (with-temp-buffer
                (insert-file-contents file)
                (buzz--parse-description robot table (file-name-directory file) seen)))))
        (setq doc nil))
       ((looking-at decl)
        (let ((params (match-string 3))
              (text (or (and doc (mapconcat #'identity (reverse doc) " "))
                        (match-string 4))))
          (buzz--add-name table (match-string 2) (match-string 1)
                          (and params (replace-regexp-in-string
                                       "\\`[ \t]+\\|[ \t]+\\'" ""
                                       (replace-regexp-in-string "[ \t]+" " " params)))
                          (and text (not (string= text "")) text)
                          robot))
        (setq doc nil))
       (t (setq doc nil)))
      (forward-line 1))))

(defun buzz--builtin-description ()
  "Return the built-in names, as `bzzc --builtins' prints them."
  (unless (equal (car buzz--builtins-cache) buzz-bzzc-program)
    (setq buzz--builtins-cache
          (cons buzz-bzzc-program
                (with-temp-buffer
                  (if (eq 0 (ignore-errors
                              (call-process buzz-bzzc-program nil t nil "--builtins")))
                      (buffer-string)
                    "")))))
  (cdr buzz--builtins-cache))

(defun buzz--names ()
  "Return a hash table of the names a script can use, with their descriptions."
  (let* ((files (mapcar #'buzz--find-description buzz-robots))
         (key (list buzz-bzzc-program files
                    (mapcar (lambda (f)
                              (and f (file-attribute-modification-time
                                      (file-attributes f))))
                            files))))
    (unless (equal key (car buzz--names-cache))
      (let ((table (make-hash-table :test #'equal))
            (builtins (buzz--builtin-description)))
        (with-temp-buffer
          (insert builtins)
          (buzz--parse-description nil table nil (list nil)))
        (dolist (file files)
          (when file
            (with-temp-buffer
              (insert-file-contents file)
              (buzz--parse-description (file-name-base file) table
                                       (file-name-directory file)
                                       (list (list (file-truename file)))))))
        (setq buzz--names-cache (cons key table))))
    (cdr buzz--names-cache)))

(defun buzz--table-keys (table)
  "Return the keys of the hash TABLE."
  (let ((keys nil))
    (maphash (lambda (k _) (push k keys)) table)
    keys))

(defun buzz--dotted-bounds ()
  "Return the bounds of the dotted name before or around the cursor."
  (save-excursion
    (let ((end (progn (skip-chars-forward "[:alnum:]_") (point))))
      (skip-chars-backward "[:alnum:]_.")
      (skip-chars-forward ".")
      (cons (point) (max (point) end)))))

(defun buzz--describe (name entry &optional arg)
  "Return the help for NAME, whose description is ENTRY.
ARG is the index of the argument to highlight."
  (let* ((params (plist-get (cdr entry) :params))
         (doc (plist-get (cdr entry) :doc))
         (robots (plist-get (cdr entry) :robots))
         (head (propertize name 'face (if (equal (car entry) "function")
                                          'font-lock-function-name-face
                                        'font-lock-variable-name-face))))
    (when params
      (let ((list (if (string= params "") nil (split-string params "[ \t]*,[ \t]*"))))
        (when (and arg list
                   (or (< arg (length list))
                       (string-suffix-p "..." (car (last list)))))
          (let ((n (min arg (1- (length list)))))
            (setf (nth n list)
                  (propertize (nth n list) 'face 'eldoc-highlight-function-argument))))
        (setq head (concat head "(" (mapconcat #'identity list ", ") ")"))))
    (concat head
            (if (and robots (not (plist-get (cdr entry) :builtin))
                     (< (length robots) (length buzz-robots)))
                (format " [%s only]" (mapconcat #'identity (reverse robots) ", "))
              "")
            (if doc (concat ": " doc) ""))))

(defun buzz--buffer-names ()
  "Return the names that the buffer declares or assigns."
  (let ((names nil))
    (save-excursion
      (save-restriction
        (widen)
        (goto-char (point-min))
        (while (re-search-forward
                (concat "\\_<\\(?:var\\|function\\)[ \t]+\\(" buzz--dotted-regexp "\\)\\|^[ \t]*\\("
                        buzz--name-regexp "\\)[ \t]*=[^=]")
                nil t)
          (unless (save-excursion (nth 8 (syntax-ppss (match-beginning 0))))
            (push (or (match-string-no-properties 1) (match-string-no-properties 2))
                  names)))))
    (delete-dups names)))

(defun buzz-completion-at-point ()
  "Complete the name at the cursor: names of the VM, the robot, and the buffer."
  (let ((ppss (syntax-ppss)))
    (unless (or (nth 3 ppss) (nth 4 ppss))
      (let* ((bounds (buzz--dotted-bounds))
             (start (car bounds))
             (end (cdr bounds)))
        (unless (and (< start end) (memq (char-after start) '(?0 ?1 ?2 ?3 ?4 ?5 ?6 ?7 ?8 ?9)))
          (let ((table (buzz--names)))
            (list start end
                  (completion-table-dynamic
                   (lambda (_)
                     (delete-dups (append (buzz--table-keys table)
                                          buzz--keywords
                                          (list "true" "false")
                                          (buzz--buffer-names)))))
                  :exclusive 'no
                  :annotation-function
                  (lambda (c)
                    (let ((entry (gethash c table)))
                      (cond (entry (concat " " (car entry)))
                            ((member c buzz--keywords) " keyword"))))
                  :company-kind
                  (lambda (c)
                    (let ((entry (gethash c table)))
                      (cond ((equal (car entry) "function") 'function)
                            (entry 'variable)
                            ((member c buzz--keywords) 'keyword)
                            (t 'variable))))
                  :company-docsig
                  (lambda (c)
                    (let ((entry (gethash c table)))
                      (and entry (buzz--describe c entry)))))))))))

(defun buzz--call-help (table)
  "Return the help for the call around the cursor, with the names in TABLE."
  (let* ((ppss (syntax-ppss))
         (open (nth 1 ppss)))
    (when (and open (eq (char-after open) ?\())
      (let* ((name (save-excursion
                     (goto-char open)
                     (skip-chars-backward " \t")
                     (buffer-substring-no-properties
                      (point)
                      (progn (skip-chars-backward "[:alnum:]_.") (point)))))
             (entry (gethash name table)))
        (when (and entry (equal (car entry) "function"))
          (let ((arg 0)
                (here (point)))
            (save-excursion
              (goto-char (1+ open))
              (while (re-search-forward "," here t)
                (when (eq (nth 1 (syntax-ppss)) open)
                  (cl-incf arg))))
            (buzz--describe name entry arg)))))))

(defun buzz-eldoc-function (&rest _)
  "Return the help for the name or the call at the cursor, for Eldoc."
  (unless (nth 8 (syntax-ppss))
    (let* ((table (buzz--names))
           (bounds (buzz--dotted-bounds))
           (name (buffer-substring-no-properties (car bounds) (cdr bounds)))
           (entry (and (< (car bounds) (cdr bounds)) (gethash name table))))
      (if entry
          (buzz--describe name entry)
        (buzz--call-help table)))))

;;
;; The mode
;;

(defvar buzz-mode-map
  (let ((map (make-sparse-keymap)))
    (define-key map (kbd "C-c C-c") #'buzz-compile)
    map)
  "Keymap of `buzz-mode'.")

(define-obsolete-function-alias 'buzz-comment-dwim #'comment-dwim "2.0")

;;;###autoload
(define-derived-mode buzz-mode prog-mode "Buzz"
  "Major mode for Buzz scripts (.bzz) and robot descriptions (.bzi).

Turn on `flymake-mode' to see the messages of the compiler as you type.
`buzz-robots' gives the robots to check the script against.

\\{buzz-mode-map}"
  :group 'buzz
  (setq-local font-lock-defaults '(buzz-font-lock-keywords))
  (setq-local comment-start "# ")
  (setq-local comment-start-skip "#+[ \t]*")
  (setq-local comment-end "")
  (setq-local indent-line-function #'buzz-indent-line)
  (setq-local indent-tabs-mode nil)
  (setq-local electric-indent-chars (append "})]" electric-indent-chars))
  (setq-local imenu-generic-expression buzz-imenu-generic-expression)
  (add-hook 'completion-at-point-functions #'buzz-completion-at-point nil t)
  (if (boundp 'eldoc-documentation-functions)
      (add-hook 'eldoc-documentation-functions #'buzz-eldoc-function nil t)
    (setq-local eldoc-documentation-function #'buzz-eldoc-function))
  (add-hook 'flymake-diagnostic-functions #'buzz-flymake nil t)
  (when buzz-electric-pair
    (electric-pair-local-mode 1)))

;;;###autoload
(add-to-list 'auto-mode-alist '("\\.bz[zi]\\'" . buzz-mode))

(provide 'buzz-mode)

;;; buzz-mode.el ends here
