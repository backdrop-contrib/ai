/**
 * @file
 * Copies AI suggestions into node form fields when an editor asks for it.
 */
(function ($) {
  'use strict';

  /**
   * Splits an autocomplete value into terms, keeping quoted commas together.
   */
  function splitTerms(value) {
    return (value.match(/\s*"(?:[^"]|"")*"|[^,]+/g) || []).map(function (term) {
      return term.trim().replace(/^"(.*)"$/, '$1').replace(/""/g, '"');
    }).filter(Boolean);
  }

  function normalize(term) {
    return term.trim().replace(/^-+\s*/, '').toLowerCase();
  }

  /**
   * Adds terms to one taxonomy field and returns the ones it could not add.
   */
  function addTerms($field, terms) {
    var $text = $field.find('input.form-autocomplete, input[type="text"]').first();
    if ($text.length) {
      // Free tagging: keep what is there and append what is missing.
      var current = splitTerms($text.val());
      var known = current.map(normalize);
      terms.forEach(function (term) {
        if (known.indexOf(normalize(term)) === -1) {
          current.push(term);
          known.push(normalize(term));
        }
      });
      $text.val(current.map(function (term) {
        return /[",]/.test(term) ? '"' + term.replace(/"/g, '""') + '"' : term;
      }).join(', ')).trigger('change');
      return [];
    }

    // Lists: choose existing terms only.
    var $select = $field.find('select').first();
    return terms.filter(function (term) {
      var added = false;
      if ($select.length) {
        $select.find('option').each(function () {
          if (!added && normalize($(this).text()) === normalize(term)) {
            // A single-value list keeps a choice the editor already made.
            if ($select.prop('multiple') || !$select.val() || $select.val() === '_none') {
              $(this).prop('selected', true);
              $select.trigger('change');
            }
            added = $(this).prop('selected');
          }
        });
        return !added;
      }
      $field.find('input[type="checkbox"], input[type="radio"]').each(function () {
        var $input = $(this);
        if (!added && normalize($field.find('label[for="' + this.id + '"]').text()) === normalize(term)) {
          if ($input.is(':checkbox') || !$field.find('input[type="radio"]:checked').filter(function () { return this.value && this.value !== '_none'; }).length) {
            $input.prop('checked', true).trigger('change');
          }
          added = $input.prop('checked');
        }
      });
      return !added;
    });
  }

  Backdrop.behaviors.aiContent = {
    attach: function (context) {
      $(context).find('.ai-content-use-title').once('ai-content').on('click', function () {
        $(this).closest('form').find('input[name="title"]').val($(this).attr('data-title')).trigger('change').trigger('focus');
      });

      $(context).find('.ai-content-add-terms').once('ai-content').on('click', function () {
        var $button = $(this);
        var $field = $button.closest('form').find('.' + $button.attr('data-field')).first();
        var skipped = addTerms($field, JSON.parse($button.attr('data-terms')));
        var message = skipped.length ? Backdrop.t('Not added: @terms', {'@terms': skipped.join(', ')}) : Backdrop.t('Added.');
        $button.siblings('.ai-content-status').html(message);
      });
    }
  };
})(jQuery);
