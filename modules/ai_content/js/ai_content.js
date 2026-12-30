/**
 * @file
 * Copies AI suggestions into node form fields when an editor asks for it.
 */
(function ($) {
  'use strict';

  Backdrop.behaviors.aiContent = {
    attach: function (context) {
      $(context).find('.ai-content-use-title').once('ai-content').on('click', function () {
        $(this).closest('form').find('input[name="title"]').val($(this).attr('data-title')).trigger('change').trigger('focus');
      });
    }
  };
})(jQuery);
