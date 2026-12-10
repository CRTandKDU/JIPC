;;; joy-mode.el --- Major mode for editing Joy programs -*- lexical-binding: t; -*-

;; Author: you
;; Keywords: languages, joy, concatenative
;; Package-Requires: ((emacs "25.1"))

;;; Commentary:
;; A major mode for the Joy concatenative language.  Derived from
;; `prog-mode' (which itself derives from `text-mode'), giving you
;; comment handling, font-lock, and indentation machinery for free.

;;; Code:

(defgroup joy nil
  "Major mode for the Joy concatenative language."
  :group 'languages)

(defcustom joy-indent-width 2
  "Number of spaces per indentation level in Joy mode."
  :type 'integer
  :group 'joy)

(defcustom joy-interpreter "joy_repl"
  "Command used to run the Joy REPL/interpreter."
  :type 'string
  :group 'joy)

;; ------------------------------------------------------------------
;; Syntax table
;; ------------------------------------------------------------------
(defvar joy-mode-syntax-table
  (let ((st (make-syntax-table)))
    ;; Single-line comments: # ... newline
    (modify-syntax-entry ?# "<"  st)
    (modify-syntax-entry ?\n ">" st)
    ;; Quotations are parentheses: [ ... ]
    (modify-syntax-entry ?\[ "(]" st)
    (modify-syntax-entry ?\] ")[" st)
    ;; Strings and character literals are both string fences
    (modify-syntax-entry ?\" "\"" st)
    (modify-syntax-entry ?\' "\"" st)
    ;; Word constituents
    (modify-syntax-entry ?_ "w" st)
    (dolist (c (number-sequence ?a ?z)) (modify-syntax-entry c "w" st))
    (dolist (c (number-sequence ?A ?Z)) (modify-syntax-entry c "w" st))
    (dolist (c (number-sequence ?0 ?9)) (modify-syntax-entry c "w" st))
    ;; Operators / punctuation
    (dolist (c '(?+ ?- ?* ?/ ?= ?< ?>)) (modify-syntax-entry c "." st))
    st)
  "Syntax table for `joy-mode'.")

;; ------------------------------------------------------------------
;; Font lock
;; ------------------------------------------------------------------
(defconst joy-primitives
  '("dup" "swap" "drop" "pop" "id" "over" "dup2" "rot" "dip"
    "div" "and" "or" "not"
    "first" "rest" "cons" "null" "uncons" "swons" "unswons"
    "concat" "append" "reverse" "at" "length"
    "split" "splitat" "partition" "set_at" "switchij"
    "type" "string" "integer" "int" "ord" "chr" "concatenate" "substring"
    "i" "times" "ifte" "map" "fold" "filter" "linrec" "binrec" "infra"
    "put" "puts" "getchar" "load")
  "Alphanumeric Joy primitives and combinators.")

(defvar joy-font-lock-keywords
  `(
    ;; DEFINE name == ... ;
    ("\\_<DEFINE\\_>" . font-lock-keyword-face)
    ("\\_<\\(\\sw+\\)\\_>[ \t]*==" 1 font-lock-function-name-face)
    ("==" . font-lock-keyword-face)
    (";"  . font-lock-keyword-face)
    ;; Booleans and numbers
    ("\\_<\\(true\\|false\\)\\_>" . font-lock-constant-face)
    ("-?[0-9]+\\_>" . font-lock-constant-face)
    ;; Word primitives
    (,(concat "\\_<" (regexp-opt joy-primitives) "\\_>") . font-lock-builtin-face)
    ;; Symbolic operators
    ("[-+*/<>=]+" . font-lock-builtin-face))
  "Font-lock rules for `joy-mode'.")

;; ------------------------------------------------------------------
;; Indentation
;; ------------------------------------------------------------------
(defun joy-indent-line ()
  "Indent the current line of Joy code."
  (interactive)
  (let* ((closing (save-excursion (back-to-indentation) (looking-at "\\s\)")))
         (depth   (save-excursion (beginning-of-line) (car (syntax-ppss))))
         (target  (* (max 0 (- depth (if closing 1 0))) joy-indent-width)))
    (if (<= (current-column) (current-indentation))
        (indent-line-to target)
      (save-excursion (indent-line-to target)))))

;; ------------------------------------------------------------------
;; Running the interpreter
;; ------------------------------------------------------------------
(defun joy-run-file ()
  "Run the Joy interpreter on the current buffer's file."
  (interactive)
  (let ((file (or buffer-file-name
                  (user-error "Save the buffer to a file first"))))
    (compile (format "%s %s" joy-interpreter file))))

;; ------------------------------------------------------------------
;; Keymap and mode definition
;; ------------------------------------------------------------------
(defvar joy-mode-map
  (let ((map (make-sparse-keymap)))
    (define-key map (kbd "RET")     #'newline-and-indent)
    (define-key map (kbd "C-c C-c") #'joy-run-file)
    map)
  "Keymap for `joy-mode'.")

;;;###autoload
(define-derived-mode joy-mode prog-mode "Joy"
  "Major mode for editing Joy programs.

\\{joy-mode-map}"
  :syntax-table joy-mode-syntax-table
  (setq-local comment-start "# ")
  (setq-local comment-end "")
  (setq-local comment-start-skip "#+\\s-*")
  (setq-local font-lock-defaults '(joy-font-lock-keywords))
  (setq-local indent-line-function #'joy-indent-line)
  (setq-local indent-tabs-mode nil)
  (setq-local electric-indent-chars '(?\[ ?\] ?\;)))

;;;###autoload
(add-to-list 'auto-mode-alist '("\\.joy\\'" . joy-mode))

(provide 'joy-mode)
;;; joy-mode.el ends here
