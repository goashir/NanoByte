import unittest

from PIL import Image
from compare import luminance_deviation, suspected_blank


class BlankRenderTests(unittest.TestCase):
    def test_missing_content_on_light_and_dark_pages(self):
        for background, foreground in [('white', 'black'), ('black', 'white')]:
            page = Image.new('RGB', (100, 100), background)
            blank = luminance_deviation(page)
            page.paste(foreground, (1, 1, 2, 2))
            sparse = luminance_deviation(page)
            page.paste(foreground, (0, 0, 10, 10))
            reference = luminance_deviation(page)
            self.assertTrue(suspected_blank(blank, [reference, reference]))
            self.assertTrue(suspected_blank(sparse, [reference, reference]))
            self.assertFalse(suspected_blank(reference, [reference, reference]))

    def test_sparse_or_missing_reference(self):
        for references in ([], [0.2], [0.2, 0], [0.02, 0.02]):
            self.assertFalse(suspected_blank(0, references))

    def test_similar_low_contrast(self):
        self.assertFalse(suspected_blank(0.02, [0.03, 0.04]))


if __name__ == '__main__':
    unittest.main()
