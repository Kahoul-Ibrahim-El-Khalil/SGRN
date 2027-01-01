<script lang="ts">
  export let has_model_prediction: boolean;
  export let model_prediction_text: string;
</script>

<section class="prediction-summary" aria-live="polite">
  <div class="prediction-heading">
    <strong>Predicted outlet dew point</strong>
    <span class:prediction-ready={has_model_prediction}>
      {has_model_prediction ? "Live" : "Waiting"}
    </span>
  </div>
  <div class="prediction-values">
    <div class="prediction-value">
      <span>H-step predicted outlet dew point</span>
      <strong>{model_prediction_text}</strong>
    </div>
  </div>
</section>
