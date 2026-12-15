(defun c-extract-declarations-to-header ()
  "Scan the current C buffer for non-static function definitions and
write their declarations into a corresponding .h buffer."
  (interactive)
  (let* ((source-buf (current-buffer))
         (file-name (or (buffer-file-name) (buffer-name)))
         (base-name (file-name-sans-extension (file-name-nondirectory file-name)))
         (header-name (concat base-name ".h"))
         (guard-name (concat (upcase (replace-regexp-in-string "[^a-zA-Z0-9]" "_" base-name)) "_H"))
         (header-buf (get-buffer-create header-name))
         (declarations '()))

    ;; Scan the C buffer for function definitions
    (save-excursion
      (goto-char (point-min))
      (while (re-search-forward "^[a-zA-Z_][^{;]*([^{;]*)[ \t\n]*{" nil t)
        (let ((brace-pos (1- (point))))
          ;; Ensure we are at the top level (not inside a struct, function, or comment)
          (save-excursion
            (goto-char brace-pos)
            (when (and (= (car (syntax-ppss)) 0)
                       (not (nth 4 (syntax-ppss))) ; not in comment
                       (not (nth 3 (syntax-ppss)))) ; not in string
              (let ((end-sig (point)))
                (c-beginning-of-statement-1)
                (let ((sig (string-trim (buffer-substring-no-properties (point) end-sig))))
                  ;; Ignore static functions, control flow keywords, and forward declarations
                  (unless (or (string-match-p "\\bstatic\\b" sig)
                              (string-match-p "\\b\\(if\\|for\\|while\\|switch\\|else\\)\\b" sig))
                    ;; Normalize internal whitespace/newlines into single spaces
                    (setq sig (replace-regexp-in-string "[ \t\n]+" " " sig))
                    (push (concat sig ";") declarations)))))))))

    ;; Populate the header buffer
    (with-current-buffer header-buf
      (erase-buffer)
      (c-mode)
      (insert (format "#ifndef %s\n#define %s\n\n" guard-name guard-name))
      (dolist (decl (nreverse declarations))
        (insert decl "\n"))
      (insert (format "\n#endif /* %s */\n" guard-name))
      (goto-char (point-min)))

    ;; Display the generated header buffer
    (switch-to-buffer-other-window header-buf)))
