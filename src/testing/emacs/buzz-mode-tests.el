;;; buzz-mode-tests.el --- Tests of buzz-mode -*- lexical-binding: t -*-

;;; Commentary:

;; Run by ctest, as:
;;
;;   emacs -Q --batch -l buzz-mode-tests.el -f ert-run-tests-batch-and-exit
;;
;; with these environment variables:
;;   BUZZ_MODE_FILE    buzz-mode.el
;;   BUZZ_TEST_BZZC    the bzzc to use
;;   BUZZ_TEST_ROBOTS  the directory of the robot descriptions (src/robots)

;;; Code:

(require 'ert)
(require 'cl-lib)
(require 'bytecomp)
(require 'imenu)

(defvar buzz-test--source (getenv "BUZZ_MODE_FILE")
  "The file of buzz-mode.")

(load buzz-test--source nil t)

(setq buzz-bzzc-program (or (getenv "BUZZ_TEST_BZZC") "bzzc"))
(setq buzz-robot-directory (getenv "BUZZ_TEST_ROBOTS"))

(defmacro buzz-test--with-buffer (text &rest body)
  "Run BODY in a `buzz-mode' buffer with TEXT, the cursor at `|' if any."
  (declare (indent 1))
  `(with-temp-buffer
     (insert ,text)
     (buzz-mode)
     (goto-char (point-min))
     (when (search-forward "|" nil t)
       (delete-char -1))
     ,@body))

(defun buzz-test--face-at (text word &optional nth)
  "Return the face of the NTH occurrence of WORD in TEXT, highlighted."
  (buzz-test--with-buffer text
    (font-lock-ensure)
    (goto-char (point-min))
    (let ((case-fold-search nil))
      (search-forward word nil nil (or nth 1)))
    (get-text-property (match-beginning 0) 'face)))

;;
;; The file itself
;;

(ert-deftest buzz-mode-byte-compiles-cleanly ()
  (let* ((dir (make-temp-file "buzz-mode-elc" t))
         (byte-compile-dest-file-function
          (lambda (_) (expand-file-name "buzz-mode.elc" dir)))
         (byte-compile-error-on-warn t))
    (unwind-protect
        (should (byte-compile-file buzz-test--source))
      (delete-directory dir t))))

(ert-deftest buzz-mode-files ()
  (dolist (name '("a.bzz" "robot.bzi"))
    (should (eq (cdr (cl-find-if (lambda (e) (string-match-p (car e) name))
                                 auto-mode-alist))
                'buzz-mode))))

;;
;; Highlighting
;;

(ert-deftest buzz-mode-highlighting ()
  (let ((text "var myVar = true\nx = 0xFF + 1e-3\nMAX = 4\nwhile(x) { log(x) }\n"))
    (should (eq (buzz-test--face-at text "var") 'font-lock-keyword-face))
    (should (eq (buzz-test--face-at text "while") 'font-lock-keyword-face))
    (should (eq (buzz-test--face-at text "true") 'font-lock-constant-face))
    (should (eq (buzz-test--face-at text "0xFF") 'font-lock-constant-face))
    (should (eq (buzz-test--face-at text "1e-3") 'font-lock-constant-face))
    (should (eq (buzz-test--face-at text "MAX") 'font-lock-constant-face))
    (should (eq (buzz-test--face-at text "log") 'font-lock-function-name-face))
    ;; A name with capitals is one name, not a constant inside a name
    (should (eq (buzz-test--face-at text "myVar") 'font-lock-variable-name-face))
    (should (eq (buzz-test--face-at text "Var") 'font-lock-variable-name-face))))

(ert-deftest buzz-mode-strings-and-comments ()
  (let ((text "a = 'has # inside' # real comment\nb = \"also # inside\"\n"))
    (should (eq (buzz-test--face-at text "inside") 'font-lock-string-face))
    (should (eq (buzz-test--face-at text "inside" 2) 'font-lock-string-face))
    (should (memq (buzz-test--face-at text "real")
                  '(font-lock-comment-face font-lock-comment-delimiter-face)))))

(ert-deftest buzz-mode-comment-region ()
  (buzz-test--with-buffer "x = 1\ny = 2\n"
    (should (equal comment-start "# "))
    (comment-region (point-min) (point-max))
    (should (equal (buffer-string) "# x = 1\n# y = 2\n"))
    (uncomment-region (point-min) (point-max))
    (should (equal (buffer-string) "x = 1\ny = 2\n"))))

;;
;; Indentation
;;

(defconst buzz-test--indented "# Comment at the top
include \"lib.bzz\"

var t = {
  .a = 1,
  .b = \"}\",
  .c = 'x # not a comment {'
}

function step(x, gain = 1.0) {
  if(x > 0) {
    log(\"positive\")
  } else if(x < 0)
    log(\"negative\")
  else
    log(\"zero\")
  while(x > 0)
    x -= 1
  foreach(t, function(k, v) {
    log(k, v)
  })
  var y = x +
    gain *
    2
  var z = x
    ? 1
    : 2
  call(1,
       2,
       function() {
         return 3
       })
  var list = [
    10,
    20
  ]
  return reduce(t, function(k, v, a) {
    return a + v
  },
    0)
}

function on_its_own_line()
{
  # A comment inside
  return nil
}

if(a and
   b)
  log(1)
log(2)
"
  "Buzz code indented as `buzz-mode' does it.")

(ert-deftest buzz-mode-indentation ()
  (buzz-test--with-buffer
      (replace-regexp-in-string "^[ \t]+" "" buzz-test--indented)
    (indent-region (point-min) (point-max))
    (should (equal (buffer-string) buzz-test--indented))))

(ert-deftest buzz-mode-indentation-uses-spaces ()
  (buzz-test--with-buffer "f(function() {\nfunction() {\nfunction() {\nfunction() {\nfunction() {\nx = 1\n"
    (indent-region (point-min) (point-max))
    (should-not (string-match-p "\t" (buffer-string)))))

(ert-deftest buzz-mode-indentation-of-descriptions ()
  (let ((text "include \"common.bzi\"\n\n# Speeds\nfunction set_wheels(l, r)\nfunction goto(x, y)\nvar pose\n"))
    (buzz-test--with-buffer text
      (indent-region (point-min) (point-max))
      (should (equal (buffer-string) text)))))

(ert-deftest buzz-mode-indentation-keeps-strings ()
  (let ((text "s = \"two\n    lines\"\n"))
    (buzz-test--with-buffer text
      (indent-region (point-min) (point-max))
      (should (equal (buffer-string) text)))))

(ert-deftest buzz-mode-tab-keeps-the-cursor ()
  ;; In the middle of the line, the cursor stays on the same character
  (buzz-test--with-buffer "if(x) {\nlog(|x)\n}\n"
    (buzz-indent-line)
    (should (equal (buffer-substring (line-beginning-position) (line-end-position))
                   "  log(x)"))
    (should (looking-at-p "x)")))
  ;; In the indentation, it goes to the first character
  (buzz-test--with-buffer "if(x) {\n|log(x)\n}\n"
    (buzz-indent-line)
    (should (looking-at-p "log"))))

(ert-deftest buzz-mode-electric-closing-brace ()
  (buzz-test--with-buffer "if(x) {\n  log(x)\n  |"
    (electric-indent-local-mode 1)
    (let ((last-command-event ?}))
      (self-insert-command 1)
      (electric-indent-post-self-insert-function))
    (should (equal (buffer-substring (line-beginning-position) (line-end-position)) "}"))))

;;
;; Imenu
;;

(ert-deftest buzz-mode-imenu ()
  (buzz-test--with-buffer "var speed = 1\nfunction step() {\n  function inner(a) { }\n}\nmath.twice = function(x) { return 2 * x }\nvar f = function() { }\n"
    (let* ((index (funcall imenu-create-index-function))
           (names (mapcar #'car (cl-remove-if-not (lambda (e) (number-or-marker-p (cdr e)))
                                                  index))))
      (should (member "step" names))
      (should (member "inner" names))
      (should (member "math.twice" names))
      (should (member "f" names))
      (should (assoc "speed" (cdr (assoc "Variables" index)))))))

;;
;; The compiler
;;

(ert-deftest buzz-mode-compile-command ()
  (let ((command nil)
        (buzz-bzzc-program "bzzc")
        (buzz-robot-directory nil))
    (cl-letf (((symbol-function 'compile) (lambda (c &rest _) (setq command c))))
      (buzz-test--with-buffer "x = 1\n"
        (setq-local buzz-robots '("footbot" "eyebot"))
        (setq-local buzz-include-path '("lib"))
        (let ((buffer-file-name "/tmp/script.bzz"))
          (buzz-compile))
        (should (equal command "bzzc --robot footbot --robot eyebot -I lib script.bzz"))
        ;; With a robot directory, the robots are given with their files
        (let ((buzz-robot-directory (getenv "BUZZ_TEST_ROBOTS"))
              (buffer-file-name "/tmp/script.bzz"))
          (buzz-compile))
        (should (string-match-p "--robot [^ ]*/footbot\\.bzi " command))))))

(defun buzz-test--flymake (text &optional robots file)
  "Return the Flymake messages for TEXT, checked against ROBOTS.
FILE is the file name of the buffer.  Each message is (TYPE LINE TEXT
MESSAGE), where TEXT is the text that the message marks."
  (buzz-test--with-buffer text
    (setq-local buzz-robots robots)
    (when file
      (setq default-directory (file-name-directory file))
      (setq buffer-file-name file))
    (unwind-protect
        (let ((result nil) (done nil))
          (buzz-flymake (lambda (diags &rest _) (setq result diags done t)))
          (with-timeout (60 (error "No answer from bzzc"))
            (while (not done) (accept-process-output nil 0.05)))
          (mapcar (lambda (d)
                    (list (flymake-diagnostic-type d)
                          (line-number-at-pos (flymake-diagnostic-beg d))
                          (buffer-substring-no-properties (flymake-diagnostic-beg d)
                                                          (flymake-diagnostic-end d))
                          (flymake-diagnostic-text d)))
                  result))
      (set-buffer-modified-p nil)
      (setq buffer-file-name nil))))

(ert-deftest buzz-mode-flymake-error ()
  ;; The error marks the right character, although bzzc counts bytes
  (let ((diags (buzz-test--flymake "var a = 1\nx = é + 2\n")))
    (should diags)
    (dolist (d diags)
      (should (eq (nth 0 d) :error))
      (should (= (nth 1 d) 2))
      (should (equal (nth 2 d) "é")))))

(ert-deftest buzz-mode-flymake-warnings ()
  (let ((diags (buzz-test--flymake
                "function f() {\n  log(\"é\"); var unused = 3\n}\nset_wheels(1, 2, 3)\n"
                '("footbot"))))
    ;; Each warning marks the name it is about, also after a non-ASCII character
    (should (cl-find-if (lambda (d) (and (eq (nth 0 d) :warning) (= (nth 1 d) 2)
                                         (equal (nth 2 d) "unused")))
                        diags))
    (should (cl-find-if (lambda (d) (and (eq (nth 0 d) :warning) (= (nth 1 d) 4)
                                         (string-match-p "argument" (nth 3 d))))
                        diags))))

(ert-deftest buzz-mode-flymake-clean-script ()
  (should (null (buzz-test--flymake "var a = 1\nlog(a)\n"))))

(ert-deftest buzz-mode-flymake-included-file ()
  (let ((dir (file-name-as-directory (make-temp-file "buzz-mode-test" t))))
    (unwind-protect
        (progn
          (with-temp-file (expand-file-name "lib.bzz" dir)
            (insert "x = = 1\n"))
          (let ((diags (buzz-test--flymake "y = 1\ninclude \"lib.bzz\"\n" nil
                                           (expand-file-name "main.bzz" dir))))
            ;; The error of the included file is shown on its include
            (should (cl-find-if (lambda (d) (and (eq (nth 0 d) :error) (= (nth 1 d) 2)
                                                 (string-prefix-p "lib.bzz:1:" (nth 3 d))))
                                diags))))
      (delete-directory dir t))))

(ert-deftest buzz-mode-flymake-robot-description ()
  (let ((dir (file-name-as-directory (make-temp-file "buzz-mode-test" t))))
    (unwind-protect
        (let ((diags (buzz-test--flymake "function ok(a)\nfunction bad(\n" nil
                                         (expand-file-name "robot.bzi" dir))))
          (should (cl-find-if (lambda (d) (and (eq (nth 0 d) :error) (= (nth 1 d) 2)))
                              diags)))
      (delete-directory dir t))))

;;
;; Names of the VM and of the robot
;;

(ert-deftest buzz-mode-names ()
  (buzz-test--with-buffer ""
    (setq-local buzz-robots '("footbot"))
    (let ((names (buzz--names)))
      ;; Built in, from bzzc --builtins
      (should (equal (plist-get (cdr (gethash "math.sqrt" names)) :params) "x"))
      ;; From footbot.bzi, with the comment above as help
      (should (equal (plist-get (cdr (gethash "set_wheels" names)) :params) "left, right"))
      (should (equal (plist-get (cdr (gethash "set_wheels" names)) :doc)
                     "Speeds of the wheels, in cm/s"))
      ;; From argos/common.bzi, which footbot.bzi includes
      (should (equal (car (gethash "debug.rays.add" names)) "function"))
      (should (equal (car (gethash "pose" names)) "var")))))

(ert-deftest buzz-mode-eldoc ()
  (buzz-test--with-buffer "set_wheels(1, |2)\nmath.sqrt(4)\n"
    (setq-local buzz-robots '("footbot"))
    (let ((help (buzz-eldoc-function)))
      (should (string-match "\\`set_wheels(left, right): Speeds" help))
      ;; The current argument is highlighted
      (should (eq (get-text-property (string-match "right" help) 'face help)
                  'eldoc-highlight-function-argument)))
    (search-forward "sqrt")
    (should (string-prefix-p "math.sqrt(x)" (buzz-eldoc-function)))))

(ert-deftest buzz-mode-eldoc-several-robots ()
  (buzz-test--with-buffer "set_wheels|(1, 2)\n"
    (setq-local buzz-robots '("footbot" "eyebot"))
    (should (string-match-p "\\[footbot only\\]" (buzz-eldoc-function)))))

(ert-deftest buzz-mode-completion ()
  (buzz-test--with-buffer "var my_speed = 1\nfunction my_step() { }\nmath.sq|\nset_w\nmy_\n"
    (setq-local buzz-robots '("footbot"))
    (let ((capf (buzz-completion-at-point)))
      (should (equal (all-completions "math.sq" (nth 2 capf)) '("math.sqrt"))))
    (forward-line 1)
    (end-of-line)
    (let ((capf (buzz-completion-at-point)))
      (should (member "set_wheels" (all-completions "set_w" (nth 2 capf))))
      (should (equal (funcall (plist-get (nthcdr 3 capf) :annotation-function) "set_wheels")
                     " function")))
    (forward-line 1)
    (end-of-line)
    (let ((capf (buzz-completion-at-point)))
      (should (equal (sort (all-completions "my_" (nth 2 capf)) #'string<)
                     '("my_speed" "my_step"))))))

(ert-deftest buzz-mode-no-completion-in-strings ()
  (buzz-test--with-buffer "s = \"math.sq|\"\n"
    (should-not (buzz-completion-at-point))))

;;; buzz-mode-tests.el ends here
